#ifndef CLIENT_SETUP_HPP
#define CLIENT_SETUP_HPP

#include <expected>
#include <filesystem>
#include <stop_token>
#include <string>

#include <nlohmann/json.hpp>

#include "autowin.hpp"
#include "reg.hpp"
#include "store.hpp"
#include "tcpcl.hpp"

namespace Node::Setup
{
    struct InstallOptions
    {
        Node::Network::Address server_addr;
        std::wstring entry_name;
        std::filesystem::path workdir = {};
        std::wstring args = {};
    };

    struct UninstallOptions
    {
        std::wstring entry_name;
        Node::Network::Address server_addr = {};
    };

    struct AutorunScopes
    {
        std::expected<Node::Autorun::Windows::InstallScope, Node::Autorun::Windows::Error> registry;
        std::expected<Node::Autorun::Windows::InstallScope, Node::Autorun::Windows::Error> startup_folder;
        std::expected<Node::Autorun::Windows::InstallScope, Node::Autorun::Windows::Error> scheduled_task;
    };

    struct AutorunEntryReport
    {
        bool installed = false;
        std::string scope;
        int error_code = 0;
    };
    struct AutorunDetailsReport
    {
        AutorunEntryReport registry;
        AutorunEntryReport startup_folder;
        AutorunEntryReport scheduled_task;
    };
    struct AutorunReport
    {
        std::string node_alias;
        bool is_admin = false;
        AutorunDetailsReport autorun;
    };
    struct UninstallReport
    {
        std::string node_alias;
        bool uninstalled = true;
    };

    inline void to_json(nlohmann::json& j, const AutorunEntryReport& e)
    {
        j = nlohmann::json::object();
        j["installed"] = e.installed;
        if (e.installed) j["scope"] = e.scope;
        else j["error_code"] = e.error_code;
    }
    NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AutorunDetailsReport, registry, startup_folder, scheduled_task)
    inline void to_json(nlohmann::json& j, const AutorunReport& r)
    {
        j = nlohmann::json::object();
        j["node-alias"] = r.node_alias;
        j["is_admin"] = r.is_admin;
        j["autorun"] = r.autorun;
    }
    inline void to_json(nlohmann::json& j, const UninstallReport& u)
    {
        j = nlohmann::json::object();
        j["node-alias"] = u.node_alias;
        j["uninstalled"] = u.uninstalled;
    }

    struct InstallResult
    {
        Node::Registration::RegistrationResult registration;
        AutorunScopes autorun;
    };

    enum class Error
    {
        AllAutorunMethodsFailed,
        StoreSyncFailed,
        RegistrationFailed,
        AutorunReportFailed,
        AutorunRemovalFailed,
        Cancelled
    };

    std::expected<InstallResult, Error> Install(const InstallOptions& options, Node::Settings::KvStore& store, std::stop_token stop_token = {});
    std::expected<void, Error> Uninstall(const UninstallOptions& options, Node::Settings::KvStore& store, std::stop_token stop_token = {});
}

#endif 
