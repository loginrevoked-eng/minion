#include "tcpcl.hpp"
#include "logger.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

namespace Node::Network {

namespace {
using Log = Node::Logging::Logger;

constexpr std::size_t kEd25519SigLen = 64;
constexpr std::array<std::uint8_t, 8> kRejectSig{'R', 'E', 'J', 'E', 'C', 'T', '!', '\0'};
} 

TcpServer::TcpServer(Address server_addr, Protocol::Channel::Session* session)
    : server_addr_(std::move(server_addr)),
      session_(session) {
    Log::Trace("TcpServer: ctor host={} port={}", server_addr_.host, server_addr_.port);
    WSADATA wsa_data{};
    if (::WSAStartup(MAKEWORD(2, 2), &wsa_data) == 0) {
        wsa_initialized_ = true;
        Log::Debug("TcpServer: WSAStartup ok");
    } else {
        Log::Error("TcpServer: WSAStartup failed err={}", ::WSAGetLastError());
    }
}

TcpServer::~TcpServer() {
    Log::Trace("TcpServer: dtor");
    disconnect();
    if (wsa_initialized_) {
        ::WSACleanup();
        wsa_initialized_ = false;
        Log::Debug("TcpServer: WSACleanup done");
    }
}

void TcpServer::set_session(Protocol::Channel::Session* session) {
    std::lock_guard<std::mutex> lock(io_mtx_);
    session_ = session;
    Log::Debug("TcpServer: session updated ({})", static_cast<const void*>(session));
}

Protocol::Channel::Session* TcpServer::session() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return session_;
}

void TcpServer::close_failed_socket(SOCKET fd) {
    Address target;
    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ != fd || sock_fd_ == INVALID_SOCKET) return;
        Log::Debug("TcpServer: closing failed connection");
        ::shutdown(sock_fd_, SD_BOTH);
        ::closesocket(sock_fd_);
        sock_fd_ = INVALID_SOCKET;
        read_buf_.clear();
        target = server_addr_;
    }

    std::function<void(TcpServer&, const Address&)> disconnect_cb;
    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        disconnect_cb = on_disconnect_;
    }
    if (disconnect_cb) disconnect_cb(*this, target);
    Log::Debug("TcpServer: disconnected from {}:{} after socket I/O failure", target.host, target.port);
}

void TcpServer::set_on_sock_create(std::function<void(TcpServer&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_sock_create_ = std::move(cb);
}

void TcpServer::set_on_connect(std::function<void(TcpServer&, const Address&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_connect_ = std::move(cb);
}

void TcpServer::set_on_disconnect(std::function<void(TcpServer&, const Address&)> cb) {
    std::lock_guard<std::mutex> lock(callbacks_mtx_);
    on_disconnect_ = std::move(cb);
}

Address TcpServer::server_address() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return server_addr_;
}

SOCKET TcpServer::sock_fd() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return sock_fd_;
}

bool TcpServer::is_connected() {
    std::lock_guard<std::mutex> lock(io_mtx_);
    return sock_fd_ != INVALID_SOCKET;
}

TcpStatus TcpServer::ensure_connected() {
    if (is_connected()) {
        return TcpStatus::Ok;
    }
    Log::Debug("TcpServer: ensure_connected triggering connect");
    return connect();
}
TcpStatus TcpServer::run_channel_handshake(SOCKET fd, Protocol::Channel::Session& sess) {
    if (sess.is_established()) {
        Log::Debug("TcpServer: channel session already established");
        return TcpStatus::Ok;
    }

    Log::Trace("TcpServer: handshake step 1 (GetHandshake)");
    auto hello = sess.GetHandshake();
    if (!hello) {
        Log::Error("TcpServer: GetHandshake failed");
        return TcpStatus::ErrHandshakeFailed;
    }
    if (!send_all_raw(fd, *hello)) {
        Log::Error("TcpServer: failed sending handshake hello");
        return TcpStatus::ErrConnectionClosed;
    }

    Log::Trace("TcpServer: handshake step 2 (recv challenge)");
    auto challenge_frame = recv_framed_raw(fd);
    if (!challenge_frame) {
        Log::Error("TcpServer: failed receiving challenge frame");
        return challenge_frame.error();
    }

    if (challenge_frame->size() < kRejectSig.size() ||
        !std::equal(kRejectSig.begin(), kRejectSig.end(), challenge_frame->begin())) {
        const std::size_t base = challenge_frame->size();
        challenge_frame->resize(base + kEd25519SigLen);
        if (auto rx = recv_exact_raw(fd, std::span<std::uint8_t>(challenge_frame->data() + base, kEd25519SigLen)); !rx) {
            Log::Error("TcpServer: failed receiving challenge signature");
            return rx.error();
        }
    }

    auto step1 = sess.CompleteChallenge(*challenge_frame);
    if (!step1) {
        Log::Error("TcpServer: CompleteChallenge step 1 failed");
        return TcpStatus::ErrHandshakeFailed;
    }
    if (!send_all_raw(fd, step1->outbound_bytes)) {
        Log::Error("TcpServer: failed sending challenge response");
        return TcpStatus::ErrConnectionClosed;
    }

    Log::Trace("TcpServer: handshake step 3 (recv verdict)");
    std::array<std::uint8_t, kEd25519SigLen> verdict_buf{};
    if (auto rx = recv_exact_raw(fd, std::span<std::uint8_t>(verdict_buf.data(), kRejectSig.size())); !rx) {
        Log::Error("TcpServer: failed receiving verdict header");
        return rx.error();
    }

    if (std::equal(kRejectSig.begin(), kRejectSig.end(), verdict_buf.begin())) {
        auto step2 = sess.CompleteChallenge(std::span<const std::uint8_t>(verdict_buf.data(), kRejectSig.size()));
        if (!step2 || !step2->handshake_complete) {
            Log::Error("TcpServer: CompleteChallenge step 2 rejected");
            return TcpStatus::ErrHandshakeFailed;
        }
    }

    if (auto rx = recv_exact_raw(
            fd,
            std::span<std::uint8_t>(verdict_buf.data() + kRejectSig.size(), kEd25519SigLen - kRejectSig.size()));
        !rx) {
        Log::Error("TcpServer: failed receiving verdict signature");
        return rx.error();
    }

    auto step2 = sess.CompleteChallenge(verdict_buf);
    if (!step2 || !step2->handshake_complete) {
        Log::Error("TcpServer: CompleteChallenge step 2 failed");
        return TcpStatus::ErrHandshakeFailed;
    }

    Log::Debug("TcpServer: channel handshake complete");
    return TcpStatus::Ok;
}

TcpStatus TcpServer::run_channel_upgrade(Protocol::Channel::Session& sess) {
    if (sess.is_established()) {
        Log::Error("TcpServer: cannot upgrade an already established channel session");
        return TcpStatus::ErrChannelUpgradeFailed;
    }

    const ChannelUpgradePacket request{.node_alias = sess.node_alias()};
    if (auto sent = send_line(nlohmann::json(request).dump()); !sent) {
        Log::Error("TcpServer: failed sending ChannelUpgrade packet");
        return TcpStatus::ErrChannelUpgradeFailed;
    }

    auto line = read_line();
    if (!line) {
        Log::Error("TcpServer: failed receiving ChannelUpgrade acknowledgement");
        return TcpStatus::ErrChannelUpgradeFailed;
    }

    const auto ack_json = nlohmann::json::parse(*line, nullptr, false);
    if (ack_json.is_discarded() || !ack_json.is_object()) {
        Log::Error("TcpServer: invalid ChannelUpgrade acknowledgement JSON");
        return TcpStatus::ErrChannelUpgradeFailed;
    }

    try {
        const auto ack = ack_json.get<ChannelUpgradeAckPacket>();
        if (ack.type != "ChannelUpgrade" || ack.version != request.version || !ack.accepted) {
            Log::Error("TcpServer: ChannelUpgrade rejected or unsupported");
            return TcpStatus::ErrChannelUpgradeFailed;
        }
    } catch (const nlohmann::json::exception& ex) {
        Log::Error("TcpServer: malformed ChannelUpgrade acknowledgement: {}", ex.what());
        return TcpStatus::ErrChannelUpgradeFailed;
    }

    Log::Debug("TcpServer: ChannelUpgrade accepted for {}", sess.node_alias());
    return TcpStatus::Ok;
}

TcpStatus TcpServer::connect() {
    if (!wsa_initialized_) {
        Log::Error("TcpServer: connect without WSA init");
        return TcpStatus::ErrWsaInit;
    }

    std::function<void(TcpServer&)> sock_cb;
    std::function<void(TcpServer&, const Address&)> connect_cb;
    Address target;
    Protocol::Channel::Session* active_session = nullptr;

    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ != INVALID_SOCKET) {
            Log::Debug("TcpServer: connect skipped, already connected");
            return TcpStatus::Ok;
        }
        target = server_addr_;
        active_session = session_;
    }

    Log::Debug("TcpServer: resolving {}:{}", target.host, target.port);
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* res = nullptr;
    std::string port_str = std::to_string(target.port);
    if (::getaddrinfo(target.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        Log::Error("TcpServer: getaddrinfo failed for {}:{}", target.host, target.port);
        return TcpStatus::ErrResolve;
    }

    SOCKET fd = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd == INVALID_SOCKET) {
        Log::Error("TcpServer: socket() failed err={}", ::WSAGetLastError());
        ::freeaddrinfo(res);
        return TcpStatus::ErrSocket;
    }
    Log::Trace("TcpServer: created socket");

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

    Log::Debug("TcpServer: connecting to {}:{}", target.host, target.port);
    if (::connect(fd, res->ai_addr, static_cast<int>(res->ai_addrlen)) == SOCKET_ERROR) {
        Log::Error("TcpServer: connect() failed err={}", ::WSAGetLastError());
        ::freeaddrinfo(res);
        std::lock_guard<std::mutex> lock(io_mtx_);
        ::closesocket(sock_fd_);
        sock_fd_ = INVALID_SOCKET;
        return TcpStatus::ErrConnect;
    }

    ::freeaddrinfo(res);

    if (active_session != nullptr) {
        TcpStatus upgrade = run_channel_upgrade(*active_session);
        if (!upgrade.is_ok()) {
            Log::Error("TcpServer: channel upgrade aborted connection to {}:{}", target.host, target.port);
            std::lock_guard<std::mutex> lock(io_mtx_);
            ::shutdown(sock_fd_, SD_BOTH);
            ::closesocket(sock_fd_);
            sock_fd_ = INVALID_SOCKET;
            return upgrade;
        }

        TcpStatus hs = run_channel_handshake(fd, *active_session);
        if (!hs.is_ok()) {
            Log::Error("TcpServer: handshake aborted connection to {}:{}", target.host, target.port);
            std::lock_guard<std::mutex> lock(io_mtx_);
            ::shutdown(sock_fd_, SD_BOTH);
            ::closesocket(sock_fd_);
            sock_fd_ = INVALID_SOCKET;
            return hs;
        }
    }

    {
        std::lock_guard<std::mutex> lock(callbacks_mtx_);
        connect_cb = on_connect_;
    }
    if (connect_cb) {
        connect_cb(*this, target);
    }

    Log::Info("TcpServer: connected to {}:{}", target.host, target.port);
    return TcpStatus::Ok;
}

void TcpServer::disconnect() {
    bool did_close = false;
    Address target;

    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ != INVALID_SOCKET) {
            Log::Debug("TcpServer: closing socket");
            ::shutdown(sock_fd_, SD_BOTH);
            ::closesocket(sock_fd_);
            sock_fd_ = INVALID_SOCKET;
            read_buf_.clear();
            target = server_addr_;
            did_close = true;
        }
    }

    if (did_close) {
        std::function<void(TcpServer&, const Address&)> disconnect_cb;
        {
            std::lock_guard<std::mutex> lock(callbacks_mtx_);
            disconnect_cb = on_disconnect_;
        }
        if (disconnect_cb) {
            disconnect_cb(*this, target);
        }
        Log::Debug("TcpServer: disconnected from {}:{}", target.host, target.port);
    }
}
}
