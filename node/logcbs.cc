#include "logcbs.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace Node::Logging {

namespace {

// Replace with your own RSA public key PEM (2048-bit or 4096-bit)
inline constexpr std::string_view kLogPublicKeyPem = R"PEM(
-----BEGIN PUBLIC KEY-----
MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA7V5f...REPLACE_WITH_YOUR_PEM...IDAQAB
-----END PUBLIC KEY-----
)PEM";

struct BioDeleter {
    void operator()(BIO* b) const noexcept { BIO_free(b); }
};
struct EvpPkeyDeleter {
    void operator()(EVP_PKEY* p) const noexcept { EVP_PKEY_free(p); }
};
struct EvpPkeyCtxDeleter {
    void operator()(EVP_PKEY_CTX* p) const noexcept { EVP_PKEY_CTX_free(p); }
};

using BioPtr        = std::unique_ptr<BIO, BioDeleter>;
using EvpPkeyPtr    = std::unique_ptr<EVP_PKEY, EvpPkeyDeleter>;
using EvpPkeyCtxPtr = std::unique_ptr<EVP_PKEY_CTX, EvpPkeyCtxDeleter>;

EVP_PKEY* GetRecipientPublicKey() {
    static EvpPkeyPtr cached_pk = []() -> EvpPkeyPtr {
        BioPtr bio(BIO_new_mem_buf(kLogPublicKeyPem.data(), static_cast<int>(kLogPublicKeyPem.size())));
        if (!bio) return nullptr;
        return EvpPkeyPtr(PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr));
    }();
    return cached_pk.get();
}

bool WriteEncryptedRecord(std::FILE* file, std::string_view plaintext) {
    if (!file) return false;

    EVP_PKEY* pubkey = GetRecipientPublicKey();
    if (!pubkey) return false;

    EvpPkeyCtxPtr ctx(EVP_PKEY_CTX_new(pubkey, nullptr));
    if (!ctx) return false;

    if (EVP_PKEY_encrypt_init(ctx.get()) <= 0) return false;
    if (EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_OAEP_PADDING) <= 0) return false;
    if (EVP_PKEY_CTX_set_rsa_oaep_md(ctx.get(), EVP_sha256()) <= 0) return false;
    if (EVP_PKEY_CTX_set_rsa_mgf1_md(ctx.get(), EVP_sha256()) <= 0) return false;

    const auto* in_ptr = reinterpret_cast<const unsigned char*>(plaintext.data());
    std::size_t out_len = 0;

    // Query required ciphertext buffer size (also fails cleanly if plaintext exceeds OAEP max length)
    if (EVP_PKEY_encrypt(ctx.get(), nullptr, &out_len, in_ptr, plaintext.size()) <= 0) {
        return false;
    }

    std::vector<std::uint8_t> ciphertext(out_len);
    if (EVP_PKEY_encrypt(ctx.get(), ciphertext.data(), &out_len, in_ptr, plaintext.size()) <= 0) {
        return false;
    }
    ciphertext.resize(out_len);

    const std::uint32_t frame_len = static_cast<std::uint32_t>(ciphertext.size());
    std::uint8_t len_prefix[4]{
        static_cast<std::uint8_t>(frame_len & 0xFF),
        static_cast<std::uint8_t>((frame_len >> 8) & 0xFF),
        static_cast<std::uint8_t>((frame_len >> 16) & 0xFF),
        static_cast<std::uint8_t>((frame_len >> 24) & 0xFF)
    };

    if (std::fwrite(len_prefix, 1, sizeof(len_prefix), file) != sizeof(len_prefix)) {
        return false;
    }
    if (std::fwrite(ciphertext.data(), 1, ciphertext.size(), file) != ciphertext.size()) {
        return false;
    }
    return true;
}

std::string FormatTimestamp(std::chrono::system_clock::time_point tp, bool iso8601 = false) {
    const std::time_t t = std::chrono::system_clock::to_time_t(tp);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        tp.time_since_epoch()) % 1000;

    std::tm tm_buf{};
#if defined(_WIN32)
    if (iso8601) {
        gmtime_s(&tm_buf, &t);
    } else {
        localtime_s(&tm_buf, &t);
    }
#else
    if (iso8601) {
        gmtime_r(&t, &tm_buf);
    } else {
        localtime_r(&t, &tm_buf);
    }
#endif

    std::ostringstream oss;
    if (iso8601) {
        oss << std::put_time(&tm_buf, "%Y-%m-%dT%H:%M:%S")
            << '.' << std::setfill('0') << std::setw(3) << ms.count() << 'Z';
    } else {
        oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S")
            << '.' << std::setfill('0') << std::setw(3) << ms.count();
    }
    return oss.str();
}

std::string EscapeJson(std::string_view str) {
    std::string out;
    out.reserve(str.size() + 8);
    for (unsigned char c : str) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string MakeLockedLogPath(const std::string& requested_path) {
    const auto now = std::chrono::system_clock::now();
    const auto epoch_sec = std::chrono::duration_cast<std::chrono::seconds>(
        now.time_since_epoch()).count();

    std::filesystem::path base(requested_path);
    std::filesystem::path dir = base.has_parent_path() ? base.parent_path() : std::filesystem::path{};
    return (dir / (std::to_string(epoch_sec) + ".locked.log")).string();
}

std::FILE* OpenLogFile(const std::string& path, bool append, std::string& out_resolved_path) {
    out_resolved_path = MakeLockedLogPath(path);
    const char* mode = append ? "ab" : "wb";
#if defined(_WIN32)
    std::FILE* f = nullptr;
    if (fopen_s(&f, out_resolved_path.c_str(), mode) != 0) {
        return nullptr;
    }
    return f;
#else
    return std::fopen(out_resolved_path.c_str(), mode);
#endif
}

} // namespace

void LogConsoleCallback::on_trace(const LogRecord& record) { Write(stdout, "TRACE", record); }
void LogConsoleCallback::on_debug(const LogRecord& record) { Write(stdout, "DEBUG", record); }
void LogConsoleCallback::on_info(const LogRecord& record)  { Write(stdout, "INFO",  record); }
void LogConsoleCallback::on_warn(const LogRecord& record)  { Write(stdout, "WARN",  record); }
void LogConsoleCallback::on_error(const LogRecord& record) { Write(stderr, "ERROR", record); }
void LogConsoleCallback::on_fatal(const LogRecord& record) { Write(stderr, "FATAL", record); }

void LogConsoleCallback::on_flush() {
    std::fflush(stdout);
    std::fflush(stderr);
}

void LogConsoleCallback::Write(std::FILE* stream, std::string_view level_tag, const LogRecord& record) {
    if (!stream) return;
    const std::string ts = FormatTimestamp(record.timestamp, false);
    std::fprintf(stream, "[%s] [%.*s] [%u:%u] %s\n",
                 ts.c_str(),
                 static_cast<int>(level_tag.size()), level_tag.data(),
                 record.line,
                 record.column,
                 record.message.c_str());
}

LogFileCallback::LogFileCallback(const std::string& file_path, bool append)
    : file_(OpenLogFile(file_path, append, path_)) {}

LogFileCallback::~LogFileCallback() {
    if (file_) {
        std::fflush(file_);
        std::fclose(file_);
        file_ = nullptr;
    }
}

bool LogFileCallback::IsOpen() const {
    return file_ != nullptr;
}

void LogFileCallback::on_trace(const LogRecord& record) { Write("TRACE", record); }
void LogFileCallback::on_debug(const LogRecord& record) { Write("DEBUG", record); }
void LogFileCallback::on_info(const LogRecord& record)  { Write("INFO",  record); }
void LogFileCallback::on_warn(const LogRecord& record)  { Write("WARN",  record); }
void LogFileCallback::on_error(const LogRecord& record) { Write("ERROR", record); }
void LogFileCallback::on_fatal(const LogRecord& record) { Write("FATAL", record); }

void LogFileCallback::on_flush() {
    if (file_) {
        std::fflush(file_);
    }
}

void LogFileCallback::Write(std::string_view level_tag, const LogRecord& record) {
    if (!file_) return;
    const std::string ts = FormatTimestamp(record.timestamp, false);

    std::ostringstream oss;
    oss << '[' << ts << "] [" << level_tag << "] ["
        << record.line << ':' << record.column << "] "
        << record.message << '\n';

    WriteEncryptedRecord(file_, oss.str());
}

LogJsonCallback::LogJsonCallback(const std::string& file_path, bool append)
    : file_(OpenLogFile(file_path, append, path_)) {}

LogJsonCallback::~LogJsonCallback() {
    if (file_) {
        std::fflush(file_);
        std::fclose(file_);
        file_ = nullptr;
    }
}

bool LogJsonCallback::IsOpen() const {
    return file_ != nullptr;
}

void LogJsonCallback::on_trace(const LogRecord& record) { Write("TRACE", record); }
void LogJsonCallback::on_debug(const LogRecord& record) { Write("DEBUG", record); }
void LogJsonCallback::on_info(const LogRecord& record)  { Write("INFO",  record); }
void LogJsonCallback::on_warn(const LogRecord& record)  { Write("WARN",  record); }
void LogJsonCallback::on_error(const LogRecord& record) { Write("ERROR", record); }
void LogJsonCallback::on_fatal(const LogRecord& record) { Write("FATAL", record); }

void LogJsonCallback::on_flush() {
    if (file_) {
        std::fflush(file_);
    }
}

void LogJsonCallback::Write(std::string_view level_tag, const LogRecord& record) {
    if (!file_) return;
    const std::string ts = FormatTimestamp(record.timestamp, true);
    const std::string escaped_msg = EscapeJson(record.message);

    std::ostringstream oss;
    oss << "{\"timestamp\":\"" << ts
        << "\",\"level\":\"" << level_tag
        << "\",\"line\":" << record.line
        << ",\"column\":" << record.column
        << ",\"message\":\"" << escaped_msg << "\"}\n";

    WriteEncryptedRecord(file_, oss.str());
}

} // namespace Node::Logging
