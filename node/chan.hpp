#ifndef CLIENT_CHAN_HPP
#define CLIENT_CHAN_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "store.hpp"

namespace Node::Protocol::Channel
{
    inline constexpr std::array<std::uint8_t, 8> kServerRejectSig{0x55, 0x4E, 0x41, 0x53, 0x54, 0x59, 0x4D, 0x46};

    enum class Error
    {
        StoreKeyMissing,
        InvalidPublicKey,
        InvalidPrivateKey,
        InvalidState,
        MalformedPacket,
        ServerRejectedChallenge,
        ServerSignatureInvalid,
        CryptoOperationFailed
    };

    enum class State
    {
        Initial,           
        AwaitingChallenge, 
        AwaitingVerdict,   
        Established,       
        Failed             
    };

    using ByteBuffer = std::vector<std::uint8_t>;

    struct ChallengeStep
    {
        ByteBuffer outbound_bytes;
        bool handshake_complete = false;
    };

    class Session
    {
    public:
        static std::expected<Session, Error> Create(const Node::Settings::KvStore& store);

        ~Session();
        Session(Session&&) noexcept;
        Session& operator=(Session&&) noexcept;

        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        
        std::expected<ByteBuffer, Error> GetHandshake();

        
        
        std::expected<ChallengeStep, Error> CompleteChallenge(std::span<const std::uint8_t> incoming);

        
        std::expected<ByteBuffer, Error> Seal(std::span<const std::uint8_t> plaintext) const;
        std::expected<ByteBuffer, Error> Open(std::span<const std::uint8_t> frame) const;

        [[nodiscard]] State current_state() const noexcept;
        [[nodiscard]] bool is_established() const noexcept;
        [[nodiscard]] const std::string& node_alias() const noexcept;

    private:
        struct Impl;
        explicit Session(std::unique_ptr<Impl> impl) noexcept;
        std::unique_ptr<Impl> impl_;
    };
}

#endif 
