#include "tcpcl.hpp"
#include "logger.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace Node::Network {

namespace {
using Log = Node::Logging::Logger;
constexpr std::size_t kEd25519SigLen = 64;
constexpr std::array<std::uint8_t, 8> kRejectSig{'R', 'E', 'J', 'E', 'C', 'T', '!', '\0'};
}

TcpResult<std::size_t> TcpServer::send_all_raw(SOCKET fd, std::span<const std::uint8_t> data) {
    Log::Trace("TcpServer: send_all_raw {} bytes", data.size());
    std::size_t total_sent = 0;
    while (total_sent < data.size()) {
        int n = ::send(
            fd,
            reinterpret_cast<const char*>(data.data() + total_sent),
            static_cast<int>(data.size() - total_sent),
            0
        );
        if (n == SOCKET_ERROR) {
            const int error = ::WSAGetLastError();
            if (error == WSAEINTR) continue;
            if (error == WSAECONNRESET) {
                Log::Info("TcpServer: peer reset connection during send; reconnecting on next operation");
            } else {
                Log::Warn("TcpServer: send() failed err={}", error);
            }
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            Log::Warn("TcpServer: send() returned 0");
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        total_sent += static_cast<std::size_t>(n);
    }
    return total_sent;
}

TcpResult<void> TcpServer::recv_exact_raw(SOCKET fd, std::span<std::uint8_t> out) {
    Log::Trace("TcpServer: recv_exact_raw {} bytes", out.size());
    std::size_t total_read = 0;
    while (total_read < out.size()) {
        int n = ::recv(
            fd,
            reinterpret_cast<char*>(out.data() + total_read),
            static_cast<int>(out.size() - total_read),
            0
        );
        if (n == SOCKET_ERROR) {
            const int error = ::WSAGetLastError();
            if (error == WSAEINTR) continue;
            if (error == WSAECONNRESET) {
                Log::Info("TcpServer: peer reset connection during receive; reconnecting on next operation");
            } else {
                Log::Warn("TcpServer: recv() failed err={}", error);
            }
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            Log::Warn("TcpServer: recv() returned 0 (EOF)");
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        total_read += static_cast<std::size_t>(n);
    }
    return {};
}

TcpResult<std::size_t> TcpServer::send_framed_raw(SOCKET fd, std::span<const std::uint8_t> frame) {
    Log::Trace("TcpServer: send_framed_raw {} bytes", frame.size());
    const auto len = static_cast<std::uint32_t>(frame.size());
    const std::array<std::uint8_t, 4> hdr{
        static_cast<std::uint8_t>((len >> 24) & 0xFF),
        static_cast<std::uint8_t>((len >> 16) & 0xFF),
        static_cast<std::uint8_t>((len >> 8) & 0xFF),
        static_cast<std::uint8_t>(len & 0xFF)
    };

    auto h_res = send_all_raw(fd, hdr);
    if (!h_res) return h_res;

    auto b_res = send_all_raw(fd, frame);
    if (!b_res) return b_res;

    return *h_res + *b_res;
}

TcpResult<Protocol::Channel::ByteBuffer> TcpServer::recv_framed_raw(SOCKET fd) {
    Log::Trace("TcpServer: recv_framed_raw");
    std::array<std::uint8_t, 4> hdr{};
    if (auto res = recv_exact_raw(fd, hdr); !res) {
        return std::unexpected(res.error());
    }

    if (std::equal(hdr.begin(), hdr.end(), kRejectSig.begin())) {
        Protocol::Channel::ByteBuffer reject_buf(kRejectSig.size());
        std::memcpy(reject_buf.data(), hdr.data(), 4);
        if (auto res = recv_exact_raw(fd, std::span<std::uint8_t>(reject_buf.data() + 4, kRejectSig.size() - 4)); !res) {
            return std::unexpected(res.error());
        }
        return reject_buf;
    }

    const std::uint32_t body_len =
        (static_cast<std::uint32_t>(hdr[0]) << 24) |
        (static_cast<std::uint32_t>(hdr[1]) << 16) |
        (static_cast<std::uint32_t>(hdr[2]) << 8) |
        static_cast<std::uint32_t>(hdr[3]);
    Log::Debug("TcpServer: recv_framed_raw body_len={}", body_len);

    Protocol::Channel::ByteBuffer frame(4 + static_cast<std::size_t>(body_len));
    std::memcpy(frame.data(), hdr.data(), 4);

    if (body_len > 0) {
        auto body_span = std::span<std::uint8_t>(frame.data() + 4, body_len);
        if (auto res = recv_exact_raw(fd, body_span); !res) {
            return std::unexpected(res.error());
        }
    }

    return frame;
}

TcpResult<std::size_t> TcpServer::send_message(std::span<const std::uint8_t> payload) {
    Log::Trace("TcpServer: send_message {} bytes", payload.size());
    if (TcpStatus st = ensure_connected(); !st.is_ok()) {
        return std::unexpected(st);
    }

    std::unique_lock<std::mutex> lock(io_mtx_);
    if (sock_fd_ == INVALID_SOCKET) {
        return std::unexpected(TcpStatus::ErrConnectionClosed);
    }

    if (session_ != nullptr) {
        Log::Debug("TcpServer: sealing message via session ({} bytes)", payload.size());
        auto sealed = session_->Seal(payload);
        if (!sealed) {
            Log::Error("TcpServer: session Seal failed");
            return std::unexpected(TcpStatus::ErrChannelSealFailed);
        }
        auto res = send_all_raw(sock_fd_, *sealed);
        if (!res) {
            const auto error = res.error();
            const SOCKET failed_fd = sock_fd_;
            lock.unlock();
            close_failed_socket(failed_fd);
            return std::unexpected(error);
        }
        return res;
    }

    auto res = send_framed_raw(sock_fd_, payload);
    if (!res) {
        const auto error = res.error();
        const SOCKET failed_fd = sock_fd_;
        lock.unlock();
        close_failed_socket(failed_fd);
        return std::unexpected(error);
    }
    return res;
}

TcpResult<std::size_t> TcpServer::send_message(std::string_view text) {
    std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(text.data()),
        text.size());
    return send_message(bytes);
}

TcpResult<Protocol::Channel::ByteBuffer> TcpServer::read_message() {
    Log::Trace("TcpServer: read_message");
    if (TcpStatus st = ensure_connected(); !st.is_ok()) {
        return std::unexpected(st);
    }

    SOCKET current_fd = INVALID_SOCKET;
    Protocol::Channel::Session* active_session = nullptr;
    {
        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ == INVALID_SOCKET) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        current_fd = sock_fd_;
        active_session = session_;
    }

    auto frame = recv_framed_raw(current_fd);
    if (!frame) {
        close_failed_socket(current_fd);
        return std::unexpected(frame.error());
    }

    if (active_session != nullptr &&
        (frame->size() < kRejectSig.size() ||
         !std::equal(kRejectSig.begin(), kRejectSig.end(), frame->begin()))) {
        const std::size_t base = frame->size();
        frame->resize(base + kEd25519SigLen);
        if (auto res = recv_exact_raw(current_fd, std::span<std::uint8_t>(frame->data() + base, kEd25519SigLen)); !res) {
            close_failed_socket(current_fd);
            return std::unexpected(res.error());
        }
    }

    if (active_session != nullptr) {
        Log::Debug("TcpServer: opening message via session ({} bytes)", frame->size());
        auto opened = active_session->Open(*frame);
        if (!opened) {
            Log::Error("TcpServer: session Open failed");
            return std::unexpected(TcpStatus::ErrChannelOpenFailed);
        }
        return *opened;
    }

    Protocol::Channel::ByteBuffer payload(frame->begin() + 4, frame->end());
    return payload;
}

TcpResult<std::size_t> TcpServer::send_line(std::string_view text) {
    Log::Trace("TcpServer: send_line {} bytes", text.size());
    if (TcpStatus st = ensure_connected(); !st.is_ok()) {
        return std::unexpected(st);
    }

    std::unique_lock<std::mutex> lock(io_mtx_);
    if (sock_fd_ == INVALID_SOCKET) {
        return std::unexpected(TcpStatus::ErrConnectionClosed);
    }

    std::span<const std::uint8_t> body_bytes(
        reinterpret_cast<const std::uint8_t*>(text.data()),
        text.size());
    auto body_res = send_all_raw(sock_fd_, body_bytes);
    if (!body_res) {
        const auto error = body_res.error();
        const SOCKET failed_fd = sock_fd_;
        lock.unlock();
        close_failed_socket(failed_fd);
        return std::unexpected(error);
    }

    const std::uint8_t nl = '\n';
    auto nl_res = send_all_raw(sock_fd_, std::span<const std::uint8_t>(&nl, 1));
    if (!nl_res) {
        const auto error = nl_res.error();
        const SOCKET failed_fd = sock_fd_;
        lock.unlock();
        close_failed_socket(failed_fd);
        return std::unexpected(error);
    }
    return *body_res + *nl_res;
}

TcpResult<std::string> TcpServer::read_line() {
    Log::Trace("TcpServer: read_line");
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
                Log::Debug("TcpServer: read_line {} bytes", line.size());
                return line;
            }
            current_fd = sock_fd_;
        }

        int n = ::recv(current_fd, chunk.data(), static_cast<int>(chunk.size()), 0);
        if (n == SOCKET_ERROR) {
            if (::WSAGetLastError() == WSAEINTR) continue;
            Log::Warn("TcpServer: read_line recv failed err={}", ::WSAGetLastError());
            close_failed_socket(current_fd);
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        if (n == 0) {
            Log::Warn("TcpServer: read_line EOF");
            close_failed_socket(current_fd);
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }

        std::lock_guard<std::mutex> lock(io_mtx_);
        if (sock_fd_ == INVALID_SOCKET) {
            return std::unexpected(TcpStatus::ErrConnectionClosed);
        }
        read_buf_.append(chunk.data(), static_cast<std::size_t>(n));
    }
}

}
