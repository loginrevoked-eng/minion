#include "poll.hpp"

#include <filesystem>
#include <utility>

#include "httpcl.hpp"
#include "logger.hpp"
#include "modapi.hpp"
#include "mods.hpp"

namespace Node::Runtime {

namespace {

using Log = Node::Logging::Logger;

void RunExtension(const std::filesystem::path& ext_path, const Node::ModApi& api)
{
    auto mod = Node::Modules::Load(ext_path);
    if (!mod)
    {
        Log::Error("Poller: failed to load extension {} ({})", ext_path.string(), std::to_underlying(mod.error()));
        return;
    }

    if (auto run_res = Node::Modules::Run(*mod, api); !run_res)
    {
        Log::Error("Poller: failed to run extension {} ({})", ext_path.string(), std::to_underlying(run_res.error()));
    }

    Node::Modules::Unload(*mod);
}

} 

Poller::Poller(Node::Settings::KvStore& cfg, Node::Settings::KvStore& store, std::stop_token stop_token, bool disconnectable)
    : disconnectable_(disconnectable)
{
    Start(cfg, store, stop_token);
}

Poller::Poller(Node::Settings::KvStore& store, std::string_view host, std::uint16_t port, std::stop_token stop_token, bool disconnectable)
    : disconnectable_(disconnectable)
{
    Start(store, host, port, stop_token);
}

Poller::~Poller()
{
    Stop();
    Join();
}

void Poller::Stop() noexcept
{
    if (poll_handle_) poll_handle_->stop();

    std::scoped_lock lock(threads_mtx_);
    for (auto& t : threads_) t.request_stop();
}

void Poller::Join()
{
    if (poll_handle_) poll_handle_->join();

    std::vector<std::jthread> local_threads;
    {
        std::scoped_lock lock(threads_mtx_);
        local_threads.swap(threads_);
    }

    for (auto& t : local_threads)
    {
        if (t.joinable()) t.join();
    }
}

void Poller::HandleExtensionPayload(Node::Settings::KvStore& store, Node::Settings::KvStore* cfg,
    const std::expected<Node::Protocol::QueryResult, Node::Protocol::QueryError>& res)
{
    if (!res)
    {
        Log::Warn("Poller: poll failed ({})", res.error().ToString());
        return;
    }

    auto plugin_name = res->get<std::string>("plugin_name");
    auto plugin_url  = res->get<std::string>("plugin_url");
    const bool renew = res->get_or<bool>("renew", false);

    if (!plugin_name || plugin_name->empty())
    {
        return;
    }

    const std::filesystem::path safe_name(*plugin_name);
    if (safe_name.filename() != safe_name || safe_name.has_parent_path() || safe_name.has_extension())
    {
        Log::Error("Poller: invalid extension name '{}'", *plugin_name);
        return;
    }

    std::scoped_lock lock(threads_mtx_);
    threads_.emplace_back([&store, cfg, name = std::move(*plugin_name), url = std::move(*plugin_url), renew](std::stop_token) {
        const std::string store_key = "extensions." + name;
        std::filesystem::path extension_path;

        if (!renew)
        {
            auto registered_path = store.GetString(store_key);
            if (registered_path && !registered_path->value.empty())
            {
                std::error_code ec;
                if (std::filesystem::is_regular_file(registered_path->value, ec) && !ec)
                {
                    extension_path = registered_path->value;
                    Log::Info("Poller: reusing registered extension '{}' at '{}'", name, extension_path.string());
                }
            }
        }

        if (extension_path.empty())
        {
            if (url.empty())
            {
                Log::Error("Poller: no download URL provided for extension '{}'", name);
                return;
            }
            Log::Info("Poller: downloading extension '{}' from {}", name, url);
            auto downloaded_path = Node::Network::HttpClient::DownloadExtension(name, url, store);
            if (!downloaded_path)
            {
                Log::Error("Poller: DownloadExtension failed for '{}'", name);
                return;
            }

            if (!store.SetString(store_key, downloaded_path->string()))
            {
                Log::Error("Poller: failed to register extension '{}' in store", name);
                return;
            }
            if (auto saved = store.SyncTo(); !saved)
            {
                Log::Error("Poller: failed to persist extension '{}' in store", name);
                return;
            }
            extension_path = std::move(*downloaded_path);
        }

        const auto api = Node::MakeModApi(&store, cfg);
        RunExtension(extension_path, api);
    });
}

void Poller::Start(Node::Settings::KvStore& cfg, Node::Settings::KvStore& store, std::stop_token stop_token)
{
    const std::string host = cfg.ReadString("server.host", "127.0.0.1");
    const std::uint16_t port = static_cast<std::uint16_t>(cfg.ReadInt32("server.port", 9000));

    Start(store, host, port, stop_token, &cfg);
}

void Poller::Start(Node::Settings::KvStore& store, std::string_view host, std::uint16_t port, std::stop_token stop_token,
    Node::Settings::KvStore* cfg)
{
    Stop();
    Join();

    const std::string node_alias = store.ReadString("identity.node_alias", "unknown");
    const std::int64_t cached = store.ReadInt64("poll.interval", 5000);
    const std::uint64_t interval_ms = cached > 0 ? static_cast<std::uint64_t>(cached) : 5000ULL;

    poll_handle_ = Node::Protocol::QueryBuilder("GetExtensions")
        .param("node_alias", node_alias)
        .disconnectable(disconnectable_)
        .with_interval(interval_ms)
        .on_result([this, &store, cfg](const auto& res) { HandleExtensionPayload(store, cfg, res); })
        .run(host, port, store, stop_token);
}

} 
