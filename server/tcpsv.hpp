#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fleet::server {

struct Address {
    std::string host = "0.0.0.0";
    uint16_t port = 0;

    std::string to_string() const {
        return host + ":" + std::to_string(port);
    }
};

struct TcpStatus {
    enum Value {
        Ok = 0,
        ErrSocket,
        ErrBind,
        ErrListen,
        ErrAccept,
        ErrConnectionClosed,
    };

    Value value;

    constexpr TcpStatus(Value v) : value(v) {}
    constexpr operator Value() const { return value; }
    explicit operator bool() const = delete;

    constexpr bool is_ok() const { return value == Ok; }

    constexpr const char* str() const {
        switch (value) {
            case Ok:                  return "Ok";
            case ErrSocket:           return "ErrSocket";
            case ErrBind:             return "ErrBind";
            case ErrListen:           return "ErrListen";
            case ErrAccept:           return "ErrAccept";
            case ErrConnectionClosed: return "ErrConnectionClosed";
        }
        return "Unknown";
    }
};

template <typename T>
using TcpResult = std::expected<T, TcpStatus>;

class TcpConnection {
public:
    TcpConnection(int fd, Address peer);
    ~TcpConnection();

    TcpResult<std::size_t> send_line(std::string_view text);
    TcpResult<std::string> read_line();
    void close();

    const Address& peer() const noexcept { return peer_; }
    int fd() const noexcept { return fd_; }

private:
    TcpResult<std::size_t> send_all(std::string_view data);

    int fd_ = -1;
    Address peer_;
    std::string read_buf_;
    std::mutex io_mtx_;
};
class TcpServer {
public:
    explicit TcpServer(Address bind_addr);
    ~TcpServer();

    void set_on_sock_create(std::function<void(TcpServer&)> cb);
    void set_on_bind(std::function<void(TcpServer&, const Address&)> cb);
    void set_on_connect(std::function<void(TcpServer&, TcpConnection&)> cb);
    void set_on_disconnect(std::function<void(TcpServer&, const Address&)> cb);
    void set_on_close(std::function<void(TcpServer&)> cb);

    TcpStatus listen();
    TcpStatus run();
    TcpStatus start();
    void join();
    void stop();

    Address address();
    int sock_fd();
    std::size_t active_clients();

private:
    void handle_client(int client_fd, Address peer);

    std::mutex server_mtx_;
    Address bind_addr_;
    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::jthread accept_thread_;

    std::mutex callbacks_mtx_;
    std::function<void(TcpServer&)> on_sock_create_;
    std::function<void(TcpServer&, const Address&)> on_bind_;
    std::function<void(TcpServer&, TcpConnection&)> on_connect_;
    std::function<void(TcpServer&, const Address&)> on_disconnect_;
    std::function<void(TcpServer&)> on_close_;

    std::mutex clients_mtx_;
    std::unordered_map<int, TcpConnection*> active_clients_;
    std::vector<std::jthread> workers_;
};

} // namespace fleet::server
