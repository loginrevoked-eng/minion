#include "chan.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <openssl/evp.h>
#include <openssl/pem.h>

#include "logger.hpp"

namespace Node::Protocol::Channel
{
    namespace
    {
        using Node::Logging::Logger;

        constexpr std::size_t kEd25519SigLen = 64;
        constexpr std::size_t kEd25519KeyLen = 32;

        struct EvpPkeyDeleter
        {
            void operator()(EVP_PKEY* p) const noexcept { EVP_PKEY_free(p); }
        };
        using UniquePKey = std::unique_ptr<EVP_PKEY, EvpPkeyDeleter>;

        struct EvpMdCtxDeleter
        {
            void operator()(EVP_MD_CTX* c) const noexcept { EVP_MD_CTX_free(c); }
        };
        using UniqueMdCtx = std::unique_ptr<EVP_MD_CTX, EvpMdCtxDeleter>;

        UniquePKey LoadEd25519PublicKey(std::string_view key_str)
        {
            if (key_str.find("-----BEGIN") != std::string_view::npos)
            {
                BIO* bio = BIO_new_mem_buf(key_str.data(), static_cast<int>(key_str.size()));
                if (!bio)
                {
                    Logger::Error("Channel: BIO_new_mem_buf failed while loading PEM public key");
                    return nullptr;
                }
                EVP_PKEY* raw = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
                BIO_free(bio);
                if (!raw)
                {
                    Logger::Error("Channel: PEM_read_bio_PUBKEY failed to parse Ed25519 public key");
                }
                return UniquePKey(raw);
            }

            if (key_str.starts_with("ssh-ed25519 "))
            {
                key_str.remove_prefix(std::string_view("ssh-ed25519 ").size());
                if (auto space_pos = key_str.find(' '); space_pos != std::string_view::npos)
                {
                    key_str = key_str.substr(0, space_pos);
                }
            }

            std::vector<std::uint8_t> decoded((key_str.size() * 3) / 4 + 4);
            int decoded_len = EVP_DecodeBlock(
                decoded.data(),
                reinterpret_cast<const unsigned char*>(key_str.data()),
                static_cast<int>(key_str.size()));

            if (decoded_len < 0)
            {
                Logger::Error("Channel: Base64 decode failed for Ed25519 public key");
                return nullptr;
            }

            while (!key_str.empty() && key_str.back() == '=')
            {
                key_str.remove_suffix(1);
                if (decoded_len > 0)
                {
                    --decoded_len;
                }
            }
            decoded.resize(static_cast<std::size_t>(decoded_len));

            if (decoded.size() == 51)
            {
                return UniquePKey(EVP_PKEY_new_raw_public_key(
                    EVP_PKEY_ED25519,
                    nullptr,
                    decoded.data() + 19,
                    kEd25519KeyLen));
            }

            if (decoded.size() == kEd25519KeyLen)
            {
                return UniquePKey(EVP_PKEY_new_raw_public_key(
                    EVP_PKEY_ED25519,
                    nullptr,
                    decoded.data(),
                    kEd25519KeyLen));
            }

            Logger::Error("Channel: Unexpected decoded Ed25519 public key length: {}", decoded.size());
            return nullptr;
        }

        UniquePKey LoadEd25519PrivateKey(std::string_view key_str)
        {
            if (key_str.find("-----BEGIN") != std::string_view::npos)
            {
                BIO* bio = BIO_new_mem_buf(key_str.data(), static_cast<int>(key_str.size()));
                if (!bio)
                {
                    Logger::Error("Channel: BIO_new_mem_buf failed while loading PEM private key");
                    return nullptr;
                }
                EVP_PKEY* raw = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
                BIO_free(bio);
                if (!raw)
                {
                    Logger::Error("Channel: PEM_read_bio_PrivateKey failed to parse Ed25519 private key");
                }
                return UniquePKey(raw);
            }

            if (key_str.size() == kEd25519KeyLen * 2 &&
                std::all_of(key_str.begin(), key_str.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
            {
                std::array<std::uint8_t, kEd25519KeyLen> raw_bytes{};
                for (std::size_t i = 0; i < kEd25519KeyLen; ++i)
                {
                    auto hex_val = [](char c) -> std::uint8_t {
                        if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
                        if (c >= 'a' && c <= 'f') return static_cast<std::uint8_t>(c - 'a' + 10);
                        return static_cast<std::uint8_t>(c - 'A' + 10);
                    };
                    raw_bytes[i] = static_cast<std::uint8_t>((hex_val(key_str[i * 2]) << 4) | hex_val(key_str[i * 2 + 1]));
                }

                return UniquePKey(EVP_PKEY_new_raw_private_key(
                    EVP_PKEY_ED25519,
                    nullptr,
                    raw_bytes.data(),
                    raw_bytes.size()));
            }

            std::vector<std::uint8_t> decoded((key_str.size() * 3) / 4 + 4);
            int decoded_len = EVP_DecodeBlock(
                decoded.data(),
                reinterpret_cast<const unsigned char*>(key_str.data()),
                static_cast<int>(key_str.size()));

            if (decoded_len < 0)
            {
                Logger::Error("Channel: Base64 decode failed for Ed25519 private key");
                return nullptr;
            }

            while (!key_str.empty() && key_str.back() == '=')
            {
                key_str.remove_suffix(1);
                if (decoded_len > 0)
                {
                    --decoded_len;
                }
            }
            decoded.resize(static_cast<std::size_t>(decoded_len));

            if (decoded.size() >= kEd25519KeyLen)
            {
                return UniquePKey(EVP_PKEY_new_raw_private_key(
                    EVP_PKEY_ED25519,
                    nullptr,
                    decoded.data(),
                    kEd25519KeyLen));
            }

            Logger::Error("Channel: Decoded Ed25519 private key too short: {} bytes", decoded.size());
            return nullptr;
        }

        std::expected<ByteBuffer, Error> SignEd25519(EVP_PKEY* priv_key, std::span<const std::uint8_t> msg)
        {
            UniqueMdCtx ctx(EVP_MD_CTX_new());
            if (!ctx || EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, priv_key) <= 0)
            {
                Logger::Error("Channel: EVP_DigestSignInit failed");
                return std::unexpected(Error::CryptoOperationFailed);
            }

            std::size_t sig_len = kEd25519SigLen;
            ByteBuffer sig(sig_len);
            if (EVP_DigestSign(ctx.get(), sig.data(), &sig_len, msg.data(), msg.size()) <= 0)
            {
                Logger::Error("Channel: EVP_DigestSign failed");
                return std::unexpected(Error::CryptoOperationFailed);
            }

            sig.resize(sig_len);
            return sig;
        }

        bool VerifyEd25519(
            const std::vector<UniquePKey>& pub_keys,
            std::span<const std::uint8_t> msg,
            std::span<const std::uint8_t> sig)
        {
            if (sig.size() != kEd25519SigLen)
            {
                Logger::Warn("Channel: Invalid Ed25519 signature size: {} (expected {})", sig.size(), kEd25519SigLen);
                return false;
            }

            for (std::size_t i = 0; i < pub_keys.size(); ++i)
            {
                UniqueMdCtx ctx(EVP_MD_CTX_new());
                if (!ctx || EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, pub_keys[i].get()) <= 0)
                {
                    Logger::Warn("Channel: EVP_DigestVerifyInit failed for server key index {}", i);
                    continue;
                }
                if (EVP_DigestVerify(ctx.get(), sig.data(), sig.size(), msg.data(), msg.size()) == 1)
                {
                    Logger::Trace("Channel: Signature verified with server key index {}", i);
                    return true;
                }
            }

            Logger::Warn("Channel: Ed25519 signature verification failed across all {} server key(s)", pub_keys.size());
            return false;
        }

        bool StartsWithRejectSig(std::span<const std::uint8_t> data) noexcept
        {
            if (data.size() < kServerRejectSig.size())
            {
                return false;
            }
            return std::equal(kServerRejectSig.begin(), kServerRejectSig.end(), data.begin());
        }

        void AppendU32BE(ByteBuffer& buf, std::uint32_t val)
        {
            buf.push_back(static_cast<std::uint8_t>((val >> 24) & 0xFF));
            buf.push_back(static_cast<std::uint8_t>((val >> 16) & 0xFF));
            buf.push_back(static_cast<std::uint8_t>((val >> 8) & 0xFF));
            buf.push_back(static_cast<std::uint8_t>(val & 0xFF));
        }

        std::uint32_t ReadU32BE(std::span<const std::uint8_t> buf) noexcept
        {
            return (static_cast<std::uint32_t>(buf[0]) << 24) |
                   (static_cast<std::uint32_t>(buf[1]) << 16) |
                   (static_cast<std::uint32_t>(buf[2]) << 8) |
                   static_cast<std::uint32_t>(buf[3]);
        }
    } 

    struct Session::Impl
    {
        State state = State::Initial;
        std::string node_alias;
        UniquePKey client_private_key;
        std::vector<UniquePKey> server_public_keys;
        ByteBuffer last_challenge_nonce;
    };

    Session::Session(std::unique_ptr<Impl> impl) noexcept
        : impl_(std::move(impl))
    {
    }

    Session::~Session() = default;
    Session::Session(Session&&) noexcept = default;
    Session& Session::operator=(Session&&) noexcept = default;

    std::expected<Session, Error> Session::Create(const Node::Settings::KvStore& store)
    {
        Logger::Debug("Channel::Session::Create: Loading identity and server keys from store");

        auto alias = store.GetString("identity.node_alias");
        if (!alias || alias->value.empty())
        {
            Logger::Error("Channel::Session::Create: Missing 'identity.node_alias' in store");
            return std::unexpected(Error::StoreKeyMissing);
        }

        auto priv_key_str = store.GetString("identity.private_key");
        if (!priv_key_str || priv_key_str->value.empty())
        {
            Logger::Error("Channel::Session::Create: Missing 'identity.private_key' in store");
            return std::unexpected(Error::StoreKeyMissing);
        }

        auto server_keys = store.GetStringArray("identity.server_public_keys");
        if (!server_keys || server_keys->value.empty())
        {
            Logger::Error("Channel::Session::Create: Missing 'identity.server_public_keys' in store");
            return std::unexpected(Error::StoreKeyMissing);
        }

        auto impl = std::make_unique<Impl>();
        impl->node_alias = std::move(alias->value);

        impl->client_private_key = LoadEd25519PrivateKey(priv_key_str->value);
        if (!impl->client_private_key)
        {
            Logger::Error("Channel::Session::Create: Failed to parse client private key for '{}'", impl->node_alias);
            return std::unexpected(Error::InvalidPrivateKey);
        }

        for (std::size_t i = 0; i < server_keys->value.size(); ++i)
        {
            auto pkey = LoadEd25519PublicKey(server_keys->value[i]);
            if (!pkey)
            {
                Logger::Error("Channel::Session::Create: Failed to parse server public key at index {}", i);
                return std::unexpected(Error::InvalidPublicKey);
            }
            impl->server_public_keys.push_back(std::move(pkey));
        }

        Logger::Info(
            "Channel::Session created for '{}' with {} trusted server key(s)",
            impl->node_alias,
            impl->server_public_keys.size());

        return Session(std::move(impl));
    }

    std::expected<ByteBuffer, Error> Session::GetHandshake()
    {
        if (!impl_ || impl_->state != State::Initial)
        {
            Logger::Error("Channel::Session::GetHandshake called in invalid state");
            return std::unexpected(Error::InvalidState);
        }

        ByteBuffer out;
        out.reserve(4 + impl_->node_alias.size());
        AppendU32BE(out, static_cast<std::uint32_t>(impl_->node_alias.size()));
        out.insert(out.end(), impl_->node_alias.begin(), impl_->node_alias.end());

        impl_->state = State::AwaitingChallenge;
        Logger::Debug("Channel::Session: Generated handshake ({} bytes) for '{}'", out.size(), impl_->node_alias);
        return out;
    }

    std::expected<ChallengeStep, Error> Session::CompleteChallenge(std::span<const std::uint8_t> incoming)
    {
        if (!impl_ || impl_->state == State::Initial || impl_->state == State::Failed)
        {
            Logger::Error("Channel::Session::CompleteChallenge called in invalid state");
            return std::unexpected(Error::InvalidState);
        }

        if (StartsWithRejectSig(incoming))
        {
            impl_->state = State::Failed;
            Logger::Error("Channel::Session: Server rejected challenge for '{}'", impl_->node_alias);
            return std::unexpected(Error::ServerRejectedChallenge);
        }

        
        if (impl_->state == State::AwaitingChallenge)
        {
            if (incoming.size() < 4 + kEd25519SigLen)
            {
                impl_->state = State::Failed;
                Logger::Error("Channel::Session: Challenge packet too short ({} bytes)", incoming.size());
                return std::unexpected(Error::MalformedPacket);
            }

            const std::uint32_t challenge_len = ReadU32BE(incoming.subspan(0, 4));
            if (incoming.size() != 4 + static_cast<std::size_t>(challenge_len) + kEd25519SigLen)
            {
                impl_->state = State::Failed;
                Logger::Error(
                    "Channel::Session: Challenge packet length mismatch (got {}, expected {})",
                    incoming.size(),
                    4 + static_cast<std::size_t>(challenge_len) + kEd25519SigLen);
                return std::unexpected(Error::MalformedPacket);
            }

            const auto challenge_span = incoming.subspan(4, challenge_len);
            const auto server_sig_span = incoming.subspan(4 + challenge_len, kEd25519SigLen);

            if (!VerifyEd25519(impl_->server_public_keys, challenge_span, server_sig_span))
            {
                impl_->state = State::Failed;
                Logger::Error("Channel::Session: Server challenge signature verification failed");
                return std::unexpected(Error::ServerSignatureInvalid);
            }

            ByteBuffer signed_transcript(challenge_span.begin(), challenge_span.end());
            signed_transcript.insert(signed_transcript.end(), impl_->node_alias.begin(), impl_->node_alias.end());

            auto client_sig = SignEd25519(impl_->client_private_key.get(), signed_transcript);
            if (!client_sig)
            {
                impl_->state = State::Failed;
                Logger::Error("Channel::Session: Failed to sign challenge response");
                return std::unexpected(client_sig.error());
            }

            impl_->last_challenge_nonce.assign(challenge_span.begin(), challenge_span.end());

            ByteBuffer out;
            out.reserve(4 + client_sig->size());
            AppendU32BE(out, static_cast<std::uint32_t>(client_sig->size()));
            out.insert(out.end(), client_sig->begin(), client_sig->end());

            impl_->state = State::AwaitingVerdict;
            Logger::Debug(
                "Channel::Session: Verified {}-byte server challenge; sending signed response ({} bytes)",
                challenge_len,
                out.size());

            return ChallengeStep{
                .outbound_bytes = std::move(out),
                .handshake_complete = false
            };
        }

        
        if (impl_->state == State::AwaitingVerdict)
        {
            if (incoming.size() != kEd25519SigLen)
            {
                impl_->state = State::Failed;
                Logger::Error(
                    "Channel::Session: Verdict packet size invalid (got {}, expected {})",
                    incoming.size(),
                    kEd25519SigLen);
                return std::unexpected(Error::MalformedPacket);
            }

            constexpr std::string_view kOkPrefix = "OK:";
            ByteBuffer expected_msg;
            expected_msg.reserve(kOkPrefix.size() + impl_->last_challenge_nonce.size());
            expected_msg.insert(expected_msg.end(), kOkPrefix.begin(), kOkPrefix.end());
            expected_msg.insert(expected_msg.end(), impl_->last_challenge_nonce.begin(), impl_->last_challenge_nonce.end());

            if (!VerifyEd25519(impl_->server_public_keys, expected_msg, incoming))
            {
                impl_->state = State::Failed;
                Logger::Error("Channel::Session: Server final verdict signature invalid");
                return std::unexpected(Error::ServerSignatureInvalid);
            }

            impl_->state = State::Established;
            Logger::Info("Channel::Session: Handshake established for '{}'", impl_->node_alias);

            return ChallengeStep{
                .outbound_bytes = {},
                .handshake_complete = true
            };
        }

        Logger::Error("Channel::Session::CompleteChallenge reached unexpected state");
        return std::unexpected(Error::InvalidState);
    }

    std::expected<ByteBuffer, Error> Session::Seal(std::span<const std::uint8_t> plaintext) const
    {
        if (!is_established())
        {
            Logger::Error("Channel::Session::Seal called before session was established");
            return std::unexpected(Error::InvalidState);
        }

        auto sig = SignEd25519(impl_->client_private_key.get(), plaintext);
        if (!sig)
        {
            Logger::Error("Channel::Session::Seal failed to sign outbound payload");
            return std::unexpected(sig.error());
        }

        ByteBuffer frame;
        frame.reserve(4 + plaintext.size() + sig->size());
        AppendU32BE(frame, static_cast<std::uint32_t>(plaintext.size()));
        frame.insert(frame.end(), plaintext.begin(), plaintext.end());
        frame.insert(frame.end(), sig->begin(), sig->end());

        Logger::Trace("Channel::Session::Seal: Sealed {}-byte payload into {}-byte frame", plaintext.size(), frame.size());
        return frame;
    }

    std::expected<ByteBuffer, Error> Session::Open(std::span<const std::uint8_t> frame) const
    {
        if (!is_established())
        {
            Logger::Error("Channel::Session::Open called before session was established");
            return std::unexpected(Error::InvalidState);
        }

        if (StartsWithRejectSig(frame))
        {
            Logger::Warn("Channel::Session::Open received server rejection frame");
            return std::unexpected(Error::ServerRejectedChallenge);
        }

        if (frame.size() < 4 + kEd25519SigLen)
        {
            Logger::Error("Channel::Session::Open: Frame too short ({} bytes)", frame.size());
            return std::unexpected(Error::MalformedPacket);
        }

        const std::uint32_t payload_len = ReadU32BE(frame.subspan(0, 4));
        if (frame.size() != 4 + static_cast<std::size_t>(payload_len) + kEd25519SigLen)
        {
            Logger::Error(
                "Channel::Session::Open: Frame length mismatch (got {}, expected {})",
                frame.size(),
                4 + static_cast<std::size_t>(payload_len) + kEd25519SigLen);
            return std::unexpected(Error::MalformedPacket);
        }

        const auto payload_span = frame.subspan(4, payload_len);
        const auto sig_span = frame.subspan(4 + payload_len, kEd25519SigLen);

        if (!VerifyEd25519(impl_->server_public_keys, payload_span, sig_span))
        {
            Logger::Error("Channel::Session::Open: Server frame signature verification failed");
            return std::unexpected(Error::ServerSignatureInvalid);
        }

        Logger::Trace("Channel::Session::Open: Opened and verified {}-byte payload", payload_len);
        return ByteBuffer(payload_span.begin(), payload_span.end());
    }

    State Session::current_state() const noexcept
    {
        return impl_ ? impl_->state : State::Failed;
    }

    bool Session::is_established() const noexcept
    {
        return current_state() == State::Established;
    }

    const std::string& Session::node_alias() const noexcept
    {
        static const std::string kEmpty;
        return impl_ ? impl_->node_alias : kEmpty;
    }
}
