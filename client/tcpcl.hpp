#ifndef TCPCL_HPP
#define TCPCL_HPP

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace fleet::client {

struct Address {
    std::string host = "127.0.0.1";
    uint16_t port = 0;

    std::string to_string() const {
        return host + ":" + std::to_string(port);
    }
};

struct TcpStatus {
    enum Value {
        Ok = 0,
        ErrWsaInit,
        ErrSocket,
        ErrResolve,
        ErrConnect,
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
            case ErrWsaInit:          return "ErrWsaInit";
            case ErrSocket:           return "ErrSocket";
            case ErrResolve:          return "ErrResolve";
            case ErrConnect:          return "ErrConnect";
            case ErrConnectionClosed: return "ErrConnectionClosed";
        }
        return "Unknown";
    }
};

template <typename T>
using TcpResult = std::expected<T, TcpStatus>;

class TcpClient {
public:
    explicit TcpClient(Address server_addr, uint64_t max_idle_ms = 0);
    ~TcpClient();

    void set_max_idle(uint64_t max_idle_ms);
    uint64_t max_idle() const;

    void set_on_sock_create(std::function<void(TcpClient&)> cb);
    void set_on_connect(std::function<void(TcpClient&, const Address&)> cb);
    void set_on_disconnect(std::function<void(TcpClient&, const Address&)> cb);

    TcpStatus connect();
    void disconnect();
    bool is_connected();

    TcpResult<std::size_t> send_line(std::string_view text);
    TcpResult<std::string> read_line();

    Address server_address();
    SOCKET sock_fd();

private:
    TcpStatus ensure_connected();
    TcpResult<std::size_t> send_all(std::string_view data);
    void start_idle_watcher();
    void stop_idle_watcher();
    void touch_activity();
    static uint64_t now_ms();

    std::mutex io_mtx_;
    Address server_addr_;
    SOCKET sock_fd_ = INVALID_SOCKET;
    bool wsa_initialized_ = false;
    std::string read_buf_;

    std::atomic<uint64_t> _max_idle{0};
    std::atomic<uint64_t> last_activity_ms_{0};
    std::thread idle_thread_;
    std::mutex idle_mtx_;
    std::condition_variable idle_cv_;
    std::atomic<bool> stop_idle_{true};

    std::mutex callbacks_mtx_;
    std::function<void(TcpClient&)> on_sock_create_;
    std::function<void(TcpClient&, const Address&)> on_connect_;
    std::function<void(TcpClient&, const Address&)> on_disconnect_;
};

} // namespace fleet::client

#endif // TCPCL_HPP
