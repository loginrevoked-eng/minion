#ifndef CLIENT_POLL_HPP
#define CLIENT_POLL_HPP

#include <cstdint>
#include <expected>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "store.hpp"
#include "query.hpp"
#include "store.hpp"

namespace Node::Runtime {

class Poller
{
public:
    Poller(Node::Settings::KvStore& cfg, Node::Settings::KvStore& store, std::stop_token stop_token = {}, bool disconnectable = true);
    Poller(Node::Settings::KvStore& store, std::string_view host, std::uint16_t port, std::stop_token stop_token = {}, bool disconnectable = true);
    ~Poller();

    Poller(const Poller&) = delete;
    Poller& operator=(const Poller&) = delete;
    Poller(Poller&&) = delete;
    Poller& operator=(Poller&&) = delete;

    void Stop() noexcept;
    void Join();

private:
    void Start(Node::Settings::KvStore& cfg, Node::Settings::KvStore& store, std::stop_token stop_token);
    void Start(Node::Settings::KvStore& store, std::string_view host, std::uint16_t port, std::stop_token stop_token,
        Node::Settings::KvStore* cfg = nullptr);
    void HandleExtensionPayload(Node::Settings::KvStore& store, Node::Settings::KvStore* cfg,
        const std::expected<Node::Protocol::QueryResult, Node::Protocol::QueryError>& res);

    bool disconnectable_ = true;
    std::optional<Node::Protocol::QueryResult> poll_handle_;

    std::mutex threads_mtx_;
    std::vector<std::jthread> threads_;
};

} 

#endif 
