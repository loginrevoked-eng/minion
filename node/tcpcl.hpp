#ifndef TCPCL_HPP
#define TCPCL_HPP

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "chan.hpp"

namespace Node::Network {

struct ChannelUpgradePacket {
    std::string type = "ChannelUpgrade";
    std::uint32_t version = 1;
    std::string node_alias;
};

struct ChannelUpgradeAckPacket {
    std::string type = "ChannelUpgrade";
    std::uint32_t version = 1;
    bool accepted = false;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ChannelUpgradePacket, type, version, node_alias)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ChannelUpgradeAckPacket, type, version, accepted)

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
        ErrHandshakeFailed,
        ErrChannelUpgradeFailed,
        ErrChannelSealFailed,
        ErrChannelOpenFailed,
    };

    Value value;

    constexpr TcpStatus(Value v) : value(v) {}
    constexpr operator Value() const { return value; }
    explicit operator bool() const = delete;

    constexpr bool is_ok() const { return value == Ok; }

    constexpr const char* str() const {
        switch (value) {
            case Ok:                   return "Ok";
            case ErrWsaInit:           return "ErrWsaInit";
            case ErrSocket:            return "ErrSocket";
            case ErrResolve:           return "ErrResolve";
            case ErrConnect:           return "ErrConnect";
            case ErrConnectionClosed:  return "ErrConnectionClosed";
            case ErrHandshakeFailed:   return "ErrHandshakeFailed";
            case ErrChannelUpgradeFailed: return "ErrChannelUpgradeFailed";
            case ErrChannelSealFailed: return "ErrChannelSealFailed";
            case ErrChannelOpenFailed: return "ErrChannelOpenFailed";
        }
        return "Unknown";
    }
};

template <typename T>
using TcpResult = std::expected<T, TcpStatus>;

class TcpServer {
public:
    explicit TcpServer(Address server_addr, Protocol::Channel::Session* session = nullptr);
    ~TcpServer();

    void set_session(Protocol::Channel::Session* session);
    Protocol::Channel::Session* session();

    void set_on_sock_create(std::function<void(TcpServer&)> cb);
    void set_on_connect(std::function<void(TcpServer&, const Address&)> cb);
    void set_on_disconnect(std::function<void(TcpServer&, const Address&)> cb);

    TcpStatus connect();
    void disconnect();
    bool is_connected();

    
    TcpResult<std::size_t> send_line(std::string_view text);
    TcpResult<std::string> read_line();

    
    TcpResult<std::size_t> send_message(std::span<const std::uint8_t> payload);
    TcpResult<std::size_t> send_message(std::string_view text);
    TcpResult<Protocol::Channel::ByteBuffer> read_message();

    Address server_address();
    SOCKET sock_fd();

private:
    TcpStatus ensure_connected();
    TcpStatus run_channel_handshake(SOCKET fd, Protocol::Channel::Session& sess);
    TcpStatus run_channel_upgrade(Protocol::Channel::Session& sess);

    TcpResult<std::size_t> send_all_raw(SOCKET fd, std::span<const std::uint8_t> data);
    TcpResult<void> recv_exact_raw(SOCKET fd, std::span<std::uint8_t> out);

    TcpResult<std::size_t> send_framed_raw(SOCKET fd, std::span<const std::uint8_t> frame);
    TcpResult<Protocol::Channel::ByteBuffer> recv_framed_raw(SOCKET fd);

    void close_failed_socket(SOCKET fd);

    std::mutex io_mtx_;
    Address server_addr_;
    SOCKET sock_fd_ = INVALID_SOCKET;
    bool wsa_initialized_ = false;
    std::string read_buf_;
    Protocol::Channel::Session* session_ = nullptr;

    std::mutex callbacks_mtx_;
    std::function<void(TcpServer&)> on_sock_create_;
    std::function<void(TcpServer&, const Address&)> on_connect_;
    std::function<void(TcpServer&, const Address&)> on_disconnect_;
};

} 

#endif 
