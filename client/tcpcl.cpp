#include "tcpcl.hpp"

#include <array>
#include <chrono>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

namespace fleet::client {

TcpClient::TcpClient(Address server_addr, uint64_t max_idle_ms)
    : server_addr_(std::move(server_addr)),
      _max_idle(max_idle_ms) {
    WSADATA wsa_data{};
    if (::WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0) {
        wsa_initialized_ = true;
    }
}

TcpClient::~TcpClient() {
    stop_idle_watcher();
    disconnect();
    if (wsa_initialized_) {
        ::WSACleanup();
        wsa_initialized_ = false;
    }
}

uint64_t TcpClient::now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count()
    );
}

void TcpClient::touch_activity() {
    last_activity_ms_.store(now_ms());
}

void TcpClient::set_max_idle(uint64_t max_idle_ms) {
    _max_idle.store(max_idle_ms);
    touch_activity();
    idle_cv_.notify_all();
}

uint64_t TcpClient::max_idle() const {
    return _max_idle.load();
}

void TcpClient::start_idle_watcher() {
    {
        std::lock_guard<std::mutex> lock(idle_mtx_);
        if (!stop_idle_.load()) {
            return;
        }
    }

    if (idle_thread_.joinable() && idle_thread_.get_id() != std::this_thread::get_id()) {
        idle_thread_.join();
    }

    std::lock_guard<std::mutex> lock(idle_mtx_);
    stop_idle_.store(false);
    idle_thread_ = std::thread([this]() {
        while (!stop_idle_.load()) {
            uint64_t limit = _max_idle.load();
            uint64_t wait_ms = (limit > 0 && limit < 250) ? limit : 250;

            std::unique_lock<std::mutex> lk(idle_mtx_);
            idle_cv_.wait_for(lk, std::chrono::milliseconds(wait_ms), [this]() {
                return stop_idle_.load();
            });

            if (stop_idle_.load()) {
                break;
            }

            limit = _max_idle.load();
            if (limit > 0 && is_connected()) {
                uint64_t elapsed = now_ms() - last_activity_ms_.load();
                if (elapsed >= limit) {
                    lk.unlock();
                    disconnect();
                    break;
                }
            }
        }
    });
}

void TcpClient::stop_idle_watcher() {
    {
        std::lock_guard<std::mutex> lock(idle_mtx_);
        if (stop_idle_.load()) {
            return;
        }
        stop_idle_.store(true);
    }
    idle_cv_.notify_all();

    if (idle_thread_.joinable() && idle_thread_.get_id() != std::this_thread::get_id()) {
        idle_thread_.join();
    }
}

void TcpClient::set_on_sock_create(std::function<void(TcpClient&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_sock_create_ = std::move(cb);
}

void TcpClient::set_on_connect(std::function<void(TcpClient&, const Address&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_connect_ = std::move(cb);
}

void TcpClient::set_on_disconnect(std::function<void(TcpClient&, const Address&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_disconnect_ = std::move(cb);
}

Address TcpClient::server_address() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return server_addr_;
}

SOCKET TcpClient::sock_fd() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return sock_fd_;
}

bool TcpClient::is_connected() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return sock_fd_ != INVALID_SOCKET;
}

TcpStatus TcpClient::ensure_connected() {
    if (is_connected()) {
        return TcpStatus::Ok;
    }
    return connect();
}

TcpStatus TcpClient::connect() {
    if (!wsa_initialized_) {
        return TcpStatus::ErrWsaInit;
    }

    std::function<void(TcpClient&)> sock_cb;
    std::function<void(TcpClient&, const Address&)> connect_cb;
    Address target;

    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ != INVALID_SOCKET) {
            return TcpStatus::Ok;
        }
        target = server_addr_;
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* res = nullptr;
    std::string port_str = std::to_string(target.port);
    if (::getaddrinfo(target.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return TcpStatus::ErrResolve;
    }

    SOCKET fd = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd == INVALID_SOCKET) {
        ::freeaddrinfo(res);
        return TcpStatus::ErrSocket;
    }

    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        sock_fd_ = fd;
    }

    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        sock_cb = on_sock_create_;
    }
    if (sock_cb) {
        sock_cb(*this);
    }

    if (::connect(fd, res->ai_addr, static_cast<int>(res->ai_addrlen)) == SOCKET_ERROR) {
        ::freeaddrinfo(res);
        std::lock_guard<std::mutex> lock(io_mtx_);
        ::closesocket(sock_fd_);
        sock_fd_ = INVALID_SOCKET;
        return TcpStatus::ErrConnect;
    }

    ::freeaddrinfo(res);

    touch_activity();
    if (_max_idle.load() > 0) {
        start_idle_watcher();
    }

    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        connect_cb = on_connect_;
    }
    if (connect_cb) {
        connect_cb(*this, target);
    }

    return TcpStatus::Ok;
}

void TcpClient::disconnect() {
    bool did_close = false;
    Address target;

    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ != INVALID_SOCKET) {
            ::shutdown(sock_fd_, SD_BOTH);
            ::closesocket(sock_fd_);
            sock_fd_ = INVALID_SOCKET;
            read_buf_.clear();
            target = server_addr_;
            did_close = true;
        }
    }

    if (did_close) {
        stop_idle_watcher();

        std::function<void(TcpClient&, const Address&)> disconnect_cb;
        {
            std::lock_guard<std::mutex> lock(callbacks_mtx_);
            disconnect_cb = on_disconnect_;
        }
        if (disconnect_cb) {
            disconnect_cb(*this, target);
        }
    }
}

TcpResult<std::size_t> TcpClient::send_all(std::string_view data) {
    std::size_t total_sent = 0;
    while (total_sent < data.size()) {
        int n = ::send(
            sock_fd_,
            data.data() + total_sent,
            static_cast<int>(data.size() - total_sent),
            0
        );
        if (n == SOCKET_ERROR) {
            if (::WSAGetLastError() == WSAEINTR) continue;
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        total_sent += static_cast<std::size_t>(n);
    }
    return total_sent;
}

TcpResult<std::size_t> TcpClient::send_line(std::string_view text) {
    if (TcpStatus st = ensure_connected(); !st.is_ok()) {
        return std::unexpected(st);
    }

    std::lock_guard<std::mutex> lock(io_mtx_);
    if (sock_fd_ == INVALID_SOCKET) {
        return std::unexpected(TcpStatus::ErrConnectionClosed);
    }

    auto body_res = send_all(text);
    if (!body_res) return body_res;

    auto nl_res = send_all("\n");
    if (!nl_res) return nl_res;

    touch_activity();
    return *body_res + *nl_res;
}

TcpResult<std::string> TcpClient::read_line() {
    if (TcpStatus st = ensure_connected(); !st.is_ok()) {
        return std::unexpected(st);
    }

    std::array<char, 4096> chunk{};

    while (true) {
        SOCKET current_fd = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(io_mtx_);
            if (sock_fd_ == INVALID_SOCKET) {
                return std::unexpected(TcpStatus::ErrConnectionClosed);
            }

            auto nl_pos = read_buf_.find('\n');
            if (nl_pos != std::string::npos) {
                std::string line = read_buf_.substr(0, nl_pos);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                read_buf_.erase(0, nl_pos + 1);
                touch_activity();
                return line;
            }
            current_fd = sock_fd_;
        }

        int n = ::recv(current_fd, chunk.data(), static_cast<int>(chunk.size()), 0);
        if (n == SOCKET_ERROR) {
            if (::WSAGetLastError() == WSAEINTR) continue;
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }

        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ == INVALID_SOCKET) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        touch_activity();
        read_buf_.append(chunk.data(), static_cast<std::size_t>(n));
    }
}

} // namespace fleet::client
