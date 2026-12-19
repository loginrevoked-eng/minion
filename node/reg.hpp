#ifndef CLIENT_REG_HPP
#define CLIENT_REG_HPP

#include <chrono>
#include <expected>
#include <stop_token>
#include <string>
#include <vector>

#include "store.hpp"
#include "tcpcl.hpp"

namespace Node::Registration
{
    enum class Error
    {
        None = 0, IdentityStoreFailed, IdentityLoadFailed, SerializationFailed,
        NetworkConnectionFailed, InvalidServerResponse, ServerRejectedRegistration,
        RegistrationStoreFailed, Cancelled
    };

    struct ErrorInfo { Error code = Error::None; std::string message; };
    struct RegistrationResult { std::string node_alias; std::vector<std::string> server_public_keys; ErrorInfo error; };

    std::expected<RegistrationResult, Error> Register(Node::Network::TcpServer& server, Node::Settings::KvStore& store);
    std::expected<RegistrationResult, Error> TryRegisterForever(Node::Network::TcpServer& server, Node::Settings::KvStore& store,
        std::stop_token stop_token = {}, std::chrono::milliseconds initial_backoff = std::chrono::seconds{1},
        std::chrono::milliseconds max_backoff = std::chrono::seconds{30});
    std::expected<void, Error> StoreRegistrationInfo(Node::Settings::KvStore& store, const RegistrationResult& info);
}

#endif
