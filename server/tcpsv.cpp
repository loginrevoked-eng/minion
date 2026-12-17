#include "tcpsv.hpp"

#include <arpa/inet.h>
#include <array>
#include <cerrno>
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace fleet::server {

// --- TcpConnection ----------------------------------------------------------

TcpConnection::TcpConnection(int fd, Address peer)
    : fd_(fd), peer_(std::move(peer)) {}

TcpConnection::~TcpConnection() {
    close();
}

void TcpConnection::close() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    if (fd_ != -1) {
        ::shutdown(fd_, SHUT_RDWR);
        ::close(fd_);
        fd_ = -1;
    }
}

TcpResult<std::size_t> TcpConnection::send_all(std::string_view data) {
    std::size_t total_sent = 0;
    while (total_sent < data.size()) {
        ssize_t n = ::send(
            fd_,
            data.data() + total_sent,
            data.size() - total_sent,
            MSG_NOSIGNAL
        );
        if (n < 0) {
            if (errno == EINTR) continue;
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        total_sent += static_cast<std::size_t>(n);
    }
    return total_sent;
}

TcpResult<std::size_t> TcpConnection::send_line(std::string_view text) {
    std::lock_guard<std::mutex> lock(io_mtx_);
    if (fd_ == -1) {
        return std::unexpected(TcpStatus::ErrConnectionClosed);
    }

    auto body_res = send_all(text);
    if (!body_res) return body_res;

    auto nl_res = send_all("\n");
    if (!nl_res) return nl_res;

    return *body_res + *nl_res;
}

TcpResult<std::string> TcpConnection::read_line() {
    std::array<char, 4096> chunk{};

    while (true) {
        int current_fd = -1;
        {
            std::lock_guard<std::mutex> lock(io_mtx_);
            if (fd_ == -1) {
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
            current_fd = fd_;
        }

        ssize_t n = ::recv(current_fd, chunk.data(), chunk.size(), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }

        std::lock_guard<std::mutex> lock(io_mtx_);
        if (fd_ == -1) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        read_buf_.append(chunk.data(), static_cast<std::size_t>(n));
    }
}

// --- TcpServer --------------------------------------------------------------

TcpServer::TcpServer(Address bind_addr)
    : bind_addr_(std::move(bind_addr)) {
    ::signal(SIGPIPE, SIG_IGN);
}

TcpServer::~TcpServer() {
    stop();
    join();
}


void TcpServer::set_on_sock_create(std::function<void(TcpServer&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_sock_create_ = std::move(cb);
}

void TcpServer::set_on_bind(std::function<void(TcpServer&, const Address&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_bind_ = std::move(cb);
}

void TcpServer::set_on_connect(std::function<void(TcpServer&, TcpConnection&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_connect_ = std::move(cb);
}

void TcpServer::set_on_disconnect(std::function<void(TcpServer&, const Address&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_disconnect_ = std::move(cb);
}

void TcpServer::set_on_close(std::function<void(TcpServer&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_close_ = std::move(cb);
}

Address TcpServer::address() {
    std::lock_guard<std::mutex> lock(server_mtx_);
    return bind_addr_;
}

int TcpServer::sock_fd() {
    std::lock_guard<std::mutex> lock(server_mtx_);
    return listen_fd_;
}

std::size_t TcpServer::active_clients() {
    std::lock_guard<std::mutex> lock(clients_mtx_);
    return active_clients_.size();
}

TcpStatus TcpServer::listen() {
    std::function<void(TcpServer&)> sock_cb;
    std::function<void(TcpServer&, const Address&)> bind_cb;
    Address current_addr;

    {
        std::lock_guard<std::mutex> lock(server_mtx_);
        if (listen_fd_ != -1) {
            return TcpStatus::Ok;
        }

        int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            return TcpStatus::ErrSocket;
        }

        listen_fd_ = fd;

        int opt = 1;
        ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(bind_addr_.port);

        if (bind_addr_.host.empty() || bind_addr_.host == "0.0.0.0") {
            addr.sin_addr.s_addr = INADDR_ANY;
        } else if (::inet_pton(AF_INET, bind_addr_.host.c_str(), &addr.sin_addr) <= 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
            return TcpStatus::ErrBind;
        }

        if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
            return TcpStatus::ErrBind;
        }

        socklen_t addr_len = sizeof(addr);
        if (::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &addr_len) == 0) {
            bind_addr_.port = ntohs(addr.sin_port);
        }

        if (::listen(listen_fd_, SOMAXCONN) < 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
            return TcpStatus::ErrListen;
        }

        current_addr = bind_addr_;
    }

    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        sock_cb = on_sock_create_;
        bind_cb = on_bind_;
    }

    if (sock_cb) sock_cb(*this);
    if (bind_cb) bind_cb(*this, current_addr);

    return TcpStatus::Ok;
}

void TcpServer::handle_client(int client_fd, Address peer) {
    TcpConnection conn(client_fd, peer);

    {
        std::lock_guard<std::mutex> lock(clients_mtx_);
        active_clients_[client_fd] = &conn;
    }

    std::function<void(TcpServer&, TcpConnection&)> connect_cb;
    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        connect_cb = on_connect_;
    }

    if (connect_cb) {
        connect_cb(*this, conn);
    }

    {
        std::lock_guard<std::mutex> lock(clients_mtx_);
        active_clients_.erase(client_fd);
    }

    conn.close();

    std::function<void(TcpServer&, const Address&)> disconnect_cb;
    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        disconnect_cb = on_disconnect_;
    }

    if (disconnect_cb) {
        disconnect_cb(*this, peer);
    }
}

TcpStatus TcpServer::run() {
    if (sock_fd() == -1) {
        if (TcpStatus status = listen(); !status.is_ok()) {
            return status;
        }
    }

    running_.store(true);

    while (running_.load()) {
        int current_listen_fd = sock_fd();
        if (current_listen_fd == -1) break;

        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);

        int client_fd = ::accept4(
            current_listen_fd,
            reinterpret_cast<sockaddr*>(&client_addr),
            &client_len,
            SOCK_CLOEXEC
        );

        if (client_fd < 0) {
            if (!running_.load()) break;
            if (errno == EINTR) continue;
            stop();
            return TcpStatus::ErrAccept;
        }

        char ip_buf[INET_ADDRSTRLEN]{};
        ::inet_ntop(AF_INET, &client_addr.sin_addr, ip_buf, sizeof(ip_buf));
        Address peer{ip_buf, ntohs(client_addr.sin_port)};

        std::lock_guard<std::mutex> lock(clients_mtx_);
        workers_.emplace_back(&TcpServer::handle_client, this, client_fd, std::move(peer));
    }

    std::vector<std::jthread> finished_workers;
    {
        std::lock_guard<std::mutex> lock(clients_mtx_);
        finished_workers = std::move(workers_);
    }

    return TcpStatus::Ok;
}

void TcpServer::stop() {
    running_.store(false);

    bool did_close = false;
    {
        std::lock_guard<std::mutex> lock(server_mtx_);
        if (listen_fd_ != -1) {
            ::shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
            did_close = true;
        }
    }

    {
        std::lock_guard<std::mutex> lock(clients_mtx_);
        for (auto& [fd, conn] : active_clients_) {
            conn->close();
        }
    }

    if (did_close) {
        std::function<void(TcpServer&)> close_cb;
        {
            std::lock_guard<std::mutex> lock(callbacks_mtx_);
            close_cb = on_close_;
        }
        if (close_cb) {
            close_cb(*this);
        }
    }
}

TcpStatus TcpServer::start() {
    if (running_.load()) {
        return TcpStatus::Ok;
    }

    // Bind & listen synchronously first so errors return immediately
    if (sock_fd() == -1) {
        if (TcpStatus status = listen(); !status.is_ok()) {
            return status;
        }
    }

    if (accept_thread_.joinable() && accept_thread_.get_id() != std::this_thread::get_id()) {
        accept_thread_.join();
    }

    accept_thread_ = std::jthread([this]() {
        (void)run();
    });

    return TcpStatus::Ok;
}

void TcpServer::join() {
    if (accept_thread_.joinable() && accept_thread_.get_id() != std::this_thread::get_id()) {
        accept_thread_.join();
    }
}


} // namespace fleet::server
