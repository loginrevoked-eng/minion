#include "query.hpp"

#include <chrono>
#include <format>
#include <iterator>

#include "logger.hpp"

namespace Node::Protocol
{
    namespace
    {
        using Log = Node::Logging::Logger;

        std::expected<QueryResult, QueryError> ParseResponse(std::string_view payload, std::string_view requested_method)
        {
            auto json = nlohmann::json::parse(payload, nullptr, false);
            if (json.is_discarded() || !json.is_object()) return std::unexpected(QueryError{QueryError::Code::InvalidJson, "invalid JSON response"});
            QueryResult out;
            out.raw = json;
            out.method = json.value("method", std::string(requested_method));
            if (json.contains("ok") && !json["ok"].is_boolean()) return std::unexpected(QueryError{QueryError::Code::MalformedResponse, "'ok' must be boolean"});
            out.ok = json.value("ok", true);
            if (!out.ok) return std::unexpected(QueryError{QueryError::Code::ServerError, json.value("error", "server returned ok=false")});
            if (!json.contains("result")) return std::unexpected(QueryError{QueryError::Code::MalformedResponse, "missing result"});
            out.result = json["result"];
            out.extra = nlohmann::json::object();
            for (auto it = json.begin(); it != json.end(); ++it)
                if (it.key() != "ok" && it.key() != "method" && it.key() != "result") out.extra[it.key()] = it.value();
            return out;
        }
    }

    std::string QueryError::ToString() const
    {
        static constexpr std::string_view names[] = {"Ok", "SessionInitFailed", "NotConnected", "ConnectFailed", "SendFailed", "RecvFailed", "InvalidJson", "ServerError", "MalformedResponse"};
        auto index = static_cast<std::size_t>(code);
        const auto base = index < std::size(names) ? names[index] : std::string_view("Unknown");
        return detail.empty() ? std::string(base) : std::string(base) + ": " + detail;
    }

    bool QueryResult::is_running() const noexcept { return handle && handle->running.load(); }
    std::uint64_t QueryResult::iterations() const noexcept { return handle ? handle->iterations.load() : 0; }
    std::jthread* QueryResult::thread_handle() noexcept { return handle ? &handle->worker : nullptr; }
    void QueryResult::stop() noexcept { if (handle) { handle->worker.request_stop(); handle->cv.notify_all(); } }
    void QueryResult::join() { if (handle && handle->worker.joinable() && handle->worker.get_id() != std::this_thread::get_id()) handle->worker.join(); }
    std::optional<QueryResult> QueryResult::latest() const
    {
        if (!handle) return *this;
        std::lock_guard lock(handle->mtx);
        return handle->latest_result;
    }
    std::optional<QueryError> QueryResult::last_error() const
    {
        if (!handle) return std::nullopt;
        std::lock_guard lock(handle->mtx);
        return handle->latest_error;
    }
    nlohmann::json QueryResult::to_json() const
    {
        auto out = extra.is_object() ? extra : nlohmann::json::object();
        out["ok"] = ok;
        if (!method.empty()) out["method"] = method;
        out["result"] = result;
        return out;
    }

    std::expected<QueryResult, QueryError> query_with_session(Node::Network::TcpServer& server, std::string_view method, nlohmann::json params)
    {
        nlohmann::json request{{"type", "query"}, {"method", method}, {"params", std::move(params)}};
        auto sent = server.send_message(request.dump());
        if (!sent) return std::unexpected(QueryError{QueryError::Code::SendFailed, sent.error().str()});
        auto received = server.read_message();
        if (!received) return std::unexpected(QueryError{QueryError::Code::RecvFailed, received.error().str()});
        std::string payload(received->begin(), received->end());
        return ParseResponse(payload, method);
    }

    std::expected<QueryResult, QueryError> query(std::string_view host, std::uint16_t port, const Node::Settings::KvStore& store,
        std::string_view method, nlohmann::json params)
    {
        auto session = Node::Protocol::Channel::Session::Create(store);
        if (!session) return std::unexpected(QueryError{QueryError::Code::SessionInitFailed, "channel session init failed"});
        Node::Network::TcpServer server(Node::Network::Address{.host = std::string(host), .port = port}, &*session);
        if (auto status = server.connect(); !status.is_ok()) return std::unexpected(QueryError{QueryError::Code::ConnectFailed, status.str()});
        auto result = query_with_session(server, method, std::move(params));
        server.disconnect();
        return result;
    }

    QueryResult QueryBuilder::run(std::string_view host, std::uint16_t port, const Node::Settings::KvStore& store,
        std::stop_token external_stop) const
    {
        QueryResult root;
        root.method = method_;
        root.handle = std::make_shared<PollHandle>();
        root.handle->running.store(true);
        auto state = root.handle;
        auto method = method_;
        auto params = params_;
        auto callback = on_result_;
        const auto interval = std::chrono::milliseconds(interval_ms_.value_or(5000));
        const bool disconnectable = disconnectable_;
        state->worker = std::jthread([state, host = std::string(host), port, &store,
            method = std::move(method), params = std::move(params), callback = std::move(callback), interval,
            disconnectable, external_stop](std::stop_token stop) mutable
        {
            (void)disconnectable;
            while (!stop.stop_requested() && !external_stop.stop_requested())
            {
                auto result = query(host, port, store, method, params);
                ++state->iterations;
                if (result)
                {
                    result->handle = state;
                    { std::lock_guard lock(state->mtx); state->latest_result = *result; state->latest_error.reset(); }
                    if (callback) callback(result);
                }
                else
                {
                    { std::lock_guard lock(state->mtx); state->latest_error = result.error(); }
                    if (callback) callback(std::unexpected(result.error()));
                }
                std::mutex wait_mutex;
                std::unique_lock wait_lock(wait_mutex);
                state->cv.wait_for(wait_lock, stop, interval, [&] { return external_stop.stop_requested(); });
            }
            state->running.store(false);
        });
        return root;
    }
}
