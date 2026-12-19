#ifndef CLIENT_PROTO_QUERY_HPP
#define CLIENT_PROTO_QUERY_HPP

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "chan.hpp"
#include "store.hpp"
#include "tcpcl.hpp"

namespace Node::Protocol
{
    struct QueryError
    {
        enum class Code { Ok, SessionInitFailed, NotConnected, ConnectFailed, SendFailed, RecvFailed, InvalidJson, ServerError, MalformedResponse };
        Code code = Code::Ok;
        std::string detail;
        [[nodiscard]] std::string ToString() const;
        [[nodiscard]] std::string str() const { return ToString(); }
    };

    struct PollHandle;
    struct QueryResult
    {
        bool ok = true;
        std::string method;
        nlohmann::json result = nullptr;
        nlohmann::json extra = nlohmann::json::object();
        nlohmann::json raw = nlohmann::json::object();
        std::shared_ptr<PollHandle> handle;

        [[nodiscard]] bool is_running() const noexcept;
        [[nodiscard]] std::uint64_t iterations() const noexcept;
        [[nodiscard]] std::jthread* thread_handle() noexcept;
        void stop() noexcept;
        void join();
        [[nodiscard]] std::optional<QueryResult> latest() const;
        [[nodiscard]] std::optional<QueryError> last_error() const;
        [[nodiscard]] bool is_ok() const noexcept { return ok; }
        [[nodiscard]] const std::string& get_method() const noexcept { return method; }
        [[nodiscard]] const nlohmann::json& get_result() const noexcept { return result; }
        [[nodiscard]] const nlohmann::json& get_extra() const noexcept { return extra; }
        [[nodiscard]] const nlohmann::json& get_raw() const noexcept { return raw; }
        [[nodiscard]] nlohmann::json to_json() const;
        [[nodiscard]] std::string dump(int indent = -1) const { return to_json().dump(indent); }
        [[nodiscard]] std::string ToString() const { return dump(); }

        template <typename T> [[nodiscard]] std::optional<T> result_as() const
        {
            try { if (result.is_null()) return std::nullopt; return result.get<T>(); }
            catch (...) { return std::nullopt; }
        }
        template <typename T> [[nodiscard]] T result_or(T fallback) const { return result_as<T>().value_or(std::move(fallback)); }
        template <typename T> [[nodiscard]] std::optional<T> get(std::string_view key) const
        {
            if (!result.is_object()) return std::nullopt;
            auto it = result.find(std::string(key));
            if (it == result.end() || it->is_null()) return std::nullopt;
            try { return it->get<T>(); } catch (...) { return std::nullopt; }
        }
        template <typename T> [[nodiscard]] T get_or(std::string_view key, T fallback) const { return get<T>(key).value_or(std::move(fallback)); }
        [[nodiscard]] bool has(std::string_view key) const noexcept { return result.is_object() && result.contains(std::string(key)); }
        [[nodiscard]] bool has_extra(std::string_view key) const noexcept { return extra.is_object() && extra.contains(std::string(key)); }
        template <typename T> [[nodiscard]] std::optional<T> get_extra_as(std::string_view key) const
        {
            if (!extra.is_object()) return std::nullopt;
            auto it = extra.find(std::string(key));
            if (it == extra.end() || it->is_null()) return std::nullopt;
            try { return it->get<T>(); } catch (...) { return std::nullopt; }
        }
        template <typename T> [[nodiscard]] T get_extra_or(std::string_view key, T fallback) const { return get_extra_as<T>(key).value_or(std::move(fallback)); }
    };

    struct PollHandle
    {
        std::mutex mtx;
        std::condition_variable_any cv;
        std::optional<QueryResult> latest_result;
        std::optional<QueryError> latest_error;
        std::atomic<std::uint64_t> iterations{0};
        std::atomic<bool> running{false};
        std::jthread worker;
    };

    [[nodiscard]] std::expected<QueryResult, QueryError> query_with_session(Node::Network::TcpServer&, std::string_view, nlohmann::json = nlohmann::json::object());
    [[nodiscard]] std::expected<QueryResult, QueryError> query(std::string_view, std::uint16_t, const Node::Settings::KvStore&, std::string_view,
        nlohmann::json = nlohmann::json::object());

    class QueryBuilder
    {
    public:
        using OnResultCallback = std::function<void(const std::expected<QueryResult, QueryError>&)>;
        explicit QueryBuilder(std::string method) : method_(std::move(method)), params_(nlohmann::json::object()) {}
        template <typename T> QueryBuilder& param(std::string_view key, T&& value) & { params_[std::string(key)] = std::forward<T>(value); return *this; }
        template <typename T> QueryBuilder&& param(std::string_view key, T&& value) && { params_[std::string(key)] = std::forward<T>(value); return std::move(*this); }
        QueryBuilder& params(nlohmann::json obj) & { if (obj.is_object()) params_ = std::move(obj); return *this; }
        QueryBuilder&& params(nlohmann::json obj) && { if (obj.is_object()) params_ = std::move(obj); return std::move(*this); }
        QueryBuilder& with_interval(std::uint64_t ms) & { interval_ms_ = ms; return *this; }
        QueryBuilder&& with_interval(std::uint64_t ms) && { interval_ms_ = ms; return std::move(*this); }
        QueryBuilder& disconnectable(bool enabled) & { disconnectable_ = enabled; return *this; }
        QueryBuilder&& disconnectable(bool enabled) && { disconnectable_ = enabled; return std::move(*this); }
        QueryBuilder& on_result(OnResultCallback cb) & { on_result_ = std::move(cb); return *this; }
        QueryBuilder&& on_result(OnResultCallback cb) && { on_result_ = std::move(cb); return std::move(*this); }
        [[nodiscard]] nlohmann::json build() const { return {{"type", "query"}, {"method", method_}, {"params", params_}}; }
        [[nodiscard]] std::string dump() const { return build().dump(); }
        [[nodiscard]] std::expected<QueryResult, QueryError> send_with_session(Node::Network::TcpServer& server) const { return query_with_session(server, method_, params_); }
        [[nodiscard]] std::expected<QueryResult, QueryError> send(std::string_view host, std::uint16_t port, const Node::Settings::KvStore& store) const { return query(host, port, store, method_, params_); }
        [[nodiscard]] QueryResult run(std::string_view host, std::uint16_t port, const Node::Settings::KvStore& store, std::stop_token external_stop = {}) const;
    private:
        std::string method_;
        nlohmann::json params_;
        std::optional<std::uint64_t> interval_ms_;
        bool disconnectable_ = true;
        OnResultCallback on_result_;
    };
}

#endif
