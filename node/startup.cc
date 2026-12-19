#include "startup.hpp"

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

#include "logcbs.hpp"
#include "logger.hpp"
#include "runtime.hpp"
#include "setup.hpp"

namespace Node::Startup {

namespace {

std::string DailyLogFilename()
{
    const std::time_t now = std::time(nullptr);
    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &now);
#else
    localtime_r(&now, &local_time);
#endif
    std::ostringstream filename;
    filename << std::put_time(&local_time, "%Y-%m-%d") << ".log";
    return filename.str();
}

} 

void RegisterDefaultPrefs(Node::Settings::KvStore& cfg)
{
    (void)cfg.RegisterDefault("home.dir", Node::Runtime::HOME_DIRECTORY.string());
    (void)cfg.RegisterDefault("logging.level", std::string("trace"));
    (void)cfg.RegisterDefault("server.host", std::string("127.0.0.1"));
    (void)cfg.RegisterDefault("server.port", std::int32_t{9000});
    (void)cfg.RegisterDefault("registration.entry_name", std::string("FleetClient"));
    (void)cfg.RegisterDefault("registration.args", std::string("--background"));
    (void)cfg.RegisterDefault("extensions.dir", (Node::Runtime::HOME_DIRECTORY / "extensions").string());
}

std::optional<Stuff> SpinUpThisMF(int argc, char* argv[])
{
    const auto stop_token = Node::Runtime::RegisterSignalHandlers();
    if (!Node::Runtime::IsSingleInstance())
    {
        return std::nullopt;
    }

    const std::filesystem::path& home_dir = Node::Runtime::HOME_DIRECTORY;
    if (home_dir.empty())
    {
        return std::nullopt;
    }
    std::error_code fs_error;
    std::filesystem::create_directories(home_dir, fs_error);
    if (fs_error)
    {
        return std::nullopt;
    }

    auto cfg_db_loader = Node::Settings::SqliteJsonLoader::Open(
        home_dir / std::string(Node::Runtime::SETTINGS_STORE_SQLITE_FILE));
    if (!cfg_db_loader)
    {
        Node::Logging::Logger::Error("Settings database open failed: {}", std::to_underlying(cfg_db_loader.error()));
        return std::nullopt;
    }
    auto cfg_res = Node::Settings::KvStore::Create(
        std::make_unique<Node::Settings::SqliteJsonLoader>(std::move(*cfg_db_loader)));
    if (!cfg_res)
    {
        Node::Logging::Logger::Error("Config store load failed: {}", std::to_underlying(cfg_res.error()));
        return std::nullopt;
    }
    auto cfg = std::make_unique<Node::Settings::KvStore>(std::move(*cfg_res));
    RegisterDefaultPrefs(*cfg);
    if (auto saved = cfg->SyncTo(); !saved)
    {
        Node::Logging::Logger::Error("Config store save failed: {}", std::to_underlying(saved.error()));
        return std::nullopt;
    }
    Node::Settings::CmdLineJsonLoader cmdline(argc, argv);
    if (auto loaded = cfg->LoadFrom(cmdline, true); !loaded)
    {
        Node::Logging::Logger::Error("Command-line settings load failed: {}", std::to_underlying(loaded.error()));
        return std::nullopt;
    }
    Node::Logging::Logger::SetLogLevelString(cfg->ReadString("logging.level", "trace"));
    Node::Logging::Logger::AddCallback(std::make_shared<Node::Logging::LogConsoleCallback>());
    Node::Logging::Logger::AddCallback(std::make_shared<Node::Logging::LogFileCallback>(
        (home_dir / DailyLogFilename()).string()));

    Node::Logging::Logger::Trace("startup: starting client");

    const std::string db_path = (home_dir / std::string(Node::Runtime::STORE_SQLITE_FILE)).string();
    Node::Logging::Logger::Trace("startup: opening store {}", db_path);
    auto db_loader = Node::Settings::SqliteJsonLoader::Open(db_path);
    if (!db_loader)
    {
        Node::Logging::Logger::Error("Store database open failed: {}", std::to_underlying(db_loader.error()));
        return std::nullopt;
    }
    auto store_res = Node::Settings::KvStore::Create(
        std::make_unique<Node::Settings::SqliteJsonLoader>(std::move(*db_loader)));
    if (!store_res)
    {
        Node::Logging::Logger::Error("Store open failed: {}", std::to_underlying(store_res.error()));
        Node::Logging::Logger::Flush();
        return std::nullopt;
    }
    Node::Logging::Logger::Debug("startup: store opened");

    auto store = std::make_unique<Node::Settings::KvStore>(std::move(*store_res));
    if (auto configured = store->RegisterDefault("home.dir", home_dir.string()); !configured)
    {
        Node::Logging::Logger::Error("startup: failed to set home.dir in store");
        return std::nullopt;
    }
    if (!store->HasKey("extensions.dir"))
    {
        if (!store->SetString("extensions.dir", cfg->ReadString("extensions.dir", (home_dir / "extensions").string())))
        {
            Node::Logging::Logger::Error("startup: failed to set extensions.dir");
            return std::nullopt;
        }
    }
    if (auto saved = store->SyncTo(); !saved)
    {
        Node::Logging::Logger::Error("startup: failed to save store settings");
        return std::nullopt;
    }

    Node::Logging::Logger::Trace("startup: checking identity.node_alias");
    if (!store->HasKey("identity.node_alias"))
    {
        Node::Logging::Logger::Debug("startup: not registered, running Setup::Install");
        const auto entry_name = cfg->ReadString("registration.entry_name", "FleetClient");
        const auto args = cfg->ReadString("registration.args", "--background");

        Node::Setup::InstallOptions install_opts{
            .server_addr = {
                .host = cfg->ReadString("server.host", "127.0.0.1"),
                .port = static_cast<uint16_t>(cfg->ReadInt32("server.port", 9000))
            },
            .entry_name = std::wstring(entry_name.begin(), entry_name.end()),
            .workdir    = std::filesystem::current_path(),
            .args       = std::wstring(args.begin(), args.end())
        };

        auto install_res = Node::Setup::Install(install_opts, *store, stop_token);
        if (!install_res)
        {
            Node::Logging::Logger::Error("Install failed: {}", std::to_underlying(install_res.error()));
            Node::Logging::Logger::Flush();
            return std::nullopt;
        }

        Node::Logging::Logger::Info("Registered! Node Alias: {}", install_res->registration.node_alias);
    }
    else
    {
        Node::Logging::Logger::Debug("startup: already registered, skipping Setup::Install");
    }

    Node::Logging::Logger::Trace("startup: creating Channel::Session from store");
    auto session_res = Node::Protocol::Channel::Session::Create(*store);
    if (!session_res)
    {
        Node::Logging::Logger::Error("Channel session init failed: {}", std::to_underlying(session_res.error()));
        Node::Logging::Logger::Flush();
        return std::nullopt;
    }
    Node::Logging::Logger::Debug("startup: Channel::Session ready for {}", session_res->node_alias());

    auto session = std::make_unique<Node::Protocol::Channel::Session>(std::move(*session_res));

    const std::string server_host = cfg->ReadString("server.host", "127.0.0.1");
    const uint16_t server_port = static_cast<uint16_t>(cfg->ReadInt32("server.port", 9000));

    Node::Logging::Logger::Trace("startup: initializing TcpServer on {}:{}", server_host, server_port);
    auto server = std::make_unique<Node::Network::TcpServer>(Node::Network::Address{.host = server_host, .port = server_port}, session.get());

    Node::Logging::Logger::Trace("startup: connecting server channel");
    if (auto st = server->connect(); !st.is_ok())
    {
        Node::Logging::Logger::Error("Server channel connect/handshake failed: {}", st.str());
        Node::Logging::Logger::Flush();
        return std::nullopt;
    }

    Node::Logging::Logger::Info("Authenticated channel established for {}!", session->node_alias());

    return Stuff{
        .stop_token = stop_token,
        .cfg = std::move(cfg),
        .store = std::move(store),
        .session = std::move(session),
        .server = std::move(server)
    };
}

} 
