#include "reg.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <random>

#include <nlohmann/json.hpp>

#include "clidgen.hpp"
#include "logger.hpp"

namespace Node::Registration
{
    namespace
    {
        using Log = Node::Logging::Logger;

        std::expected<std::vector<std::string>, Error> ParseKeys(const nlohmann::json& body)
        {
            const char* field = body.contains("server-public-keys") ? "server-public-keys" :
                body.contains("server-public-key") ? "server-public-key" : nullptr;
            if (!field) return std::unexpected(Error::InvalidServerResponse);
            const auto& value = body[field];
            std::vector<std::string> keys;
            if (value.is_string()) keys.push_back(value.get<std::string>());
            else if (value.is_array())
            {
                for (const auto& item : value)
                {
                    if (!item.is_string() || item.get<std::string>().empty()) return std::unexpected(Error::InvalidServerResponse);
                    keys.push_back(item.get<std::string>());
                }
            }
            else return std::unexpected(Error::InvalidServerResponse);
            if (keys.empty()) return std::unexpected(Error::InvalidServerResponse);
            return keys;
        }

        bool IsLocalFatal(Error error)
        {
            return error == Error::IdentityStoreFailed || error == Error::IdentityLoadFailed ||
                error == Error::SerializationFailed || error == Error::RegistrationStoreFailed;
        }
    }

    std::expected<RegistrationResult, Error> Register(Node::Network::TcpServer& server, Node::Settings::KvStore& store)
    {
        if (auto saved = Node::Identity::Generator::StoreClientIdentifier(store.db()); !saved)
            return std::unexpected(Error::IdentityStoreFailed);
        auto identity = Node::Identity::Generator::LoadClientIdentifier(store.db());
        if (!identity) return std::unexpected(Error::IdentityLoadFailed);
        auto payload = Node::Identity::Generator::ClientIdentityJson(*identity);
        if (!payload || !payload->contains("private_key") || !(*payload)["private_key"].is_string())
            return std::unexpected(Error::SerializationFailed);
        const std::string private_key = (*payload)["private_key"].get<std::string>();
        payload->erase("private_key");
        nlohmann::json envelope{{"op", "register"}, {"data", *payload}};
        if (!server.send_line(envelope.dump()))
        {
            server.disconnect();
            return std::unexpected(Error::NetworkConnectionFailed);
        }
        auto line = server.read_line();
        if (!line)
        {
            server.disconnect();
            return std::unexpected(Error::NetworkConnectionFailed);
        }
        auto body = nlohmann::json::parse(*line, nullptr, false);
        if (body.is_discarded() || !body.is_object()) return std::unexpected(Error::InvalidServerResponse);
        if (body.contains("error") && !body["error"].is_null() &&
            (!body["error"].is_string() || !body["error"].get<std::string>().empty()))
        {
            return RegistrationResult{.error = {.code = Error::ServerRejectedRegistration,
                .message = body["error"].is_string() ? body["error"].get<std::string>() : "registration rejected"}};
        }
        if (!body.contains("node-alias") || !body["node-alias"].is_string()) return std::unexpected(Error::InvalidServerResponse);
        auto keys = ParseKeys(body);
        if (!keys) return std::unexpected(keys.error());
        RegistrationResult result{.node_alias = body["node-alias"].get<std::string>(), .server_public_keys = std::move(*keys)};
        if (!store.SetString("identity.private_key", private_key) || !StoreRegistrationInfo(store, result))
            return std::unexpected(Error::RegistrationStoreFailed);
        Log::Info("Register: registered alias '{}'", result.node_alias);
        return result;
    }

    std::expected<RegistrationResult, Error> TryRegisterForever(Node::Network::TcpServer& server, Node::Settings::KvStore& store,
        std::stop_token stop_token, std::chrono::milliseconds initial_backoff, std::chrono::milliseconds max_backoff)
    {
        auto backoff = initial_backoff;
        std::mt19937 rng{std::random_device{}()};
        std::uniform_int_distribution<int> jitter(0, 500);
        std::mutex mutex;
        std::condition_variable_any cv;
        while (!stop_token.stop_requested())
        {
            auto result = Register(server, store);
            if (result && result->error.code == Error::None) return result;
            if (!result && IsLocalFatal(result.error())) return std::unexpected(result.error());
            std::unique_lock lock(mutex);
            cv.wait_for(lock, stop_token, std::min(backoff + std::chrono::milliseconds(jitter(rng)), max_backoff),
                [&] { return stop_token.stop_requested(); });
            backoff = std::min(backoff * 2, max_backoff);
        }
        return std::unexpected(Error::Cancelled);
    }

    std::expected<void, Error> StoreRegistrationInfo(Node::Settings::KvStore& store, const RegistrationResult& info)
    {
        if (info.error.code != Error::None || info.node_alias.empty() || info.server_public_keys.empty())
            return std::unexpected(Error::RegistrationStoreFailed);
        if (!store.SetString("identity.node_alias", info.node_alias) ||
            !store.SetStringArray("identity.server_public_keys", info.server_public_keys) || !store.SyncTo())
            return std::unexpected(Error::RegistrationStoreFailed);
        return {};
    }
}
