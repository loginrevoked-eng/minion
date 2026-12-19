#include "setup.hpp"
#include "logger.hpp"

#include <string_view>
#include <utility>

namespace Node::Setup
{
    namespace
    {
        using Log = Node::Logging::Logger;
        namespace WinAuto = Node::Autorun::Windows;

        std::string WideToUtf8(std::wstring_view value)
        {
            if (value.empty()) return {};
            auto encoded = std::filesystem::path(value).u8string();
            return std::string(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        }

        std::string_view ScopeToString(const std::expected<WinAuto::InstallScope, WinAuto::Error>& result) noexcept
        {
            if (!result) return "none";
            return *result == WinAuto::InstallScope::MachineWide ? "machine_wide" : "user_wide";
        }

        AutorunEntryReport EntryReport(const std::expected<WinAuto::InstallScope, WinAuto::Error>& result)
        {
            if (result) return {.installed = true, .scope = std::string(ScopeToString(result)), .error_code = 0};
            return {.installed = false, .scope = {}, .error_code = std::to_underlying(result.error())};
        }

        std::expected<void, Error> StoreAutorunInfo(Node::Settings::KvStore& store, std::wstring_view entry_name, const AutorunScopes& scopes)
        {
            if (!store.SetString("autorun.entry_name", WideToUtf8(entry_name)) ||
                !store.SetBool("autorun.is_admin", WinAuto::IsRunningAsAdmin()) ||
                !store.SetString("autorun.registry_scope", ScopeToString(scopes.registry)) ||
                !store.SetString("autorun.startup_folder_scope", ScopeToString(scopes.startup_folder)) ||
                !store.SetString("autorun.scheduled_task_scope", ScopeToString(scopes.scheduled_task)) || !store.SyncTo())
                return std::unexpected(Error::StoreSyncFailed);
            return {};
        }

        std::expected<void, Error> ReportAutorunsOverTcp(Node::Network::TcpServer& server, const AutorunReport& report)
        {
            nlohmann::json envelope = nlohmann::json::object();
            envelope["op"] = "autorun";
            envelope["data"] = report;
            if (!server.send_line(envelope.dump())) return std::unexpected(Error::AutorunReportFailed);
            auto line = server.read_line();
            if (!line) return std::unexpected(Error::AutorunReportFailed);
            auto body = nlohmann::json::parse(*line, nullptr, false);
            if (body.is_discarded() || !body.is_object()) return std::unexpected(Error::AutorunReportFailed);
            if (body.contains("error") && !body["error"].is_null() &&
                (!body["error"].is_string() || !body["error"].get<std::string>().empty()))
                return std::unexpected(Error::AutorunReportFailed);
            return {};
        }
    }

    std::expected<InstallResult, Error> Install(const InstallOptions& options, Node::Settings::KvStore& store, std::stop_token stop_token)
    {
        AutorunScopes scopes{
            .registry = WinAuto::AddRegistryEntryForCurrentProcess({.entry_name = options.entry_name, .args = options.args}),
            .startup_folder = WinAuto::AddStartupFolderEntryForCurrentProcess({.entry_name = options.entry_name, .workdir = options.workdir, .args = options.args}),
            .scheduled_task = WinAuto::AddScheduledTaskEntryForCurrentProcess({.task_name = options.entry_name, .workdir = options.workdir, .args = options.args})
        };
        if (!scopes.registry && !scopes.startup_folder && !scopes.scheduled_task)
            return std::unexpected(Error::AllAutorunMethodsFailed);

        Node::Network::TcpServer server(options.server_addr);
        auto reg = Node::Registration::TryRegisterForever(server, store, stop_token);
        if (!reg)
            return std::unexpected(reg.error() == Node::Registration::Error::Cancelled ? Error::Cancelled : Error::RegistrationFailed);

        if (auto stored = StoreAutorunInfo(store, options.entry_name, scopes); !stored) return std::unexpected(stored.error());
        AutorunReport report{
            .node_alias = reg->node_alias,
            .is_admin = WinAuto::IsRunningAsAdmin(),
            .autorun = {.registry = EntryReport(scopes.registry), .startup_folder = EntryReport(scopes.startup_folder), .scheduled_task = EntryReport(scopes.scheduled_task)}
        };
        if (auto sent = ReportAutorunsOverTcp(server, report); !sent) return std::unexpected(sent.error());
        return InstallResult{.registration = std::move(*reg), .autorun = std::move(scopes)};
    }

    std::expected<void, Error> Uninstall(const UninstallOptions& options, Node::Settings::KvStore& store, std::stop_token)
    {
        auto registry = WinAuto::RemoveRegistryEntry(options.entry_name);
        auto startup = WinAuto::RemoveStartupFolderEntry(options.entry_name);
        auto task = WinAuto::RemoveScheduledTaskEntry(options.entry_name);
        if (!registry || !startup || !task) return std::unexpected(Error::AutorunRemovalFailed);

        if (options.server_addr.port != 0)
        {
            if (auto alias = store.GetString("identity.node_alias"); alias && !alias->value.empty())
            {
                Node::Network::TcpServer server(options.server_addr);
                nlohmann::json envelope = nlohmann::json::object();
                envelope["op"] = "uninstall";
                envelope["data"] = UninstallReport{.node_alias = alias->value, .uninstalled = true};
                if (server.send_line(envelope.dump())) (void)server.read_line();
            }
        }

        for (const std::string_view key : {
                 "autorun.entry_name", "autorun.is_admin", "autorun.registry_scope",
                 "autorun.startup_folder_scope", "autorun.scheduled_task_scope",
                 "identity.node_alias", "identity.server_public_keys"})
        {
            (void)store.RemoveKey(key);
        }
        if (!store.SyncTo()) return std::unexpected(Error::StoreSyncFailed);
        return {};
    }
}
