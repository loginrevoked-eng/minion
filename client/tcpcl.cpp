#include "tcpcl.hpp"

#include <array>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

TcpClient::TcpClient(Address server_addr)
    : server_addr_(std::move(server_addr)) {
    WSADATA wsa_data{};
    if (::WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0) {
        wsa_initialized_ = true;
    }
}

TcpClient::~TcpClient() {
    disconnect();
    if (wsa_initialized_) {
        ::WSACleanup();
        wsa_initialized_ = false;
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
    std::lock_guard<std::mutex> lock(io_mtx_);
    if (sock_fd_ == INVALID_SOCKET) {
        return std::unexpected(TcpStatus::ErrConnectionClosed);
    }

    auto body_res = send_all(text);
    if (!body_res) return body_res;

    auto nl_res = send_all("\n");
    if (!nl_res) return nl_res;

    return *body_res + *nl_res;
}

TcpResult<std::string> TcpClient::read_line() {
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
        read_buf_.append(chunk.data(), static_cast<std::size_t>(n));
    }
}
