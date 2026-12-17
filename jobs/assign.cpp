#include "assign.hpp"

#include <chrono>

namespace fleet::jobs {

JobAssigner::JobAssigner(fleet::jobs::db::SQLite& db,
                         uint64_t poll_interval_ms,
                         uint32_t expiry_sec)
    : db_(db),
      interval_ms_(poll_interval_ms < 100 ? 100 : poll_interval_ms),
      _expiry(expiry_sec) {}

JobAssigner::~JobAssigner() {
    stop();
    join();
}

std::string JobAssigner::error_str(AssignError err) {
    switch (err) {
        case AssignError::NotEligible: return "NotEligible";
    }
    return "Unknown";
}

uint64_t JobAssigner::now_sec() const {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
}

bool JobAssigner::is_expired(uint64_t creation_date, uint64_t now) const {
    if (_expiry == 0) {
        return false;
    }
    return now >= creation_date && (now - creation_date) >= static_cast<uint64_t>(_expiry);
}

std::expected<void, fleet::jobs::db::DbError> JobAssigner::sync() {
    uint64_t now = now_sec();
    if (_expiry > 0 && now >= static_cast<uint64_t>(_expiry)) {
        auto del_res = db_.delete_expired_jobs(now - static_cast<uint64_t>(_expiry));
        if (!del_res) {
            return std::unexpected(del_res.error());
        }
    }

    auto rows = db_.fetch_jobs();
    if (!rows) {
        return std::unexpected(rows.error());
    }

    std::lock_guard<std::mutex> lock(cache_mtx_);
    cache_ = std::move(*rows);
    return {};
}

void JobAssigner::start() {
    {
        std::lock_guard<std::mutex> lock(stop_mtx_);
        if (!stop_.load()) {
            return;
        }
    }

    join();

    std::lock_guard<std::mutex> lock(stop_mtx_);
    stop_.store(false);
    thread_ = std::thread([this]() {
        while (!stop_.load()) {
            sync();

            std::unique_lock<std::mutex> lk(stop_mtx_);
            stop_cv_.wait_for(lk, std::chrono::milliseconds(interval_ms_), [this]() {
                return stop_.load();
            });
        }
    });
}

void JobAssigner::stop() {
    {
        std::lock_guard<std::mutex> lock(stop_mtx_);
        if (stop_.load()) {
            return;
        }
        stop_.store(true);
    }
    stop_cv_.notify_all();
}

void JobAssigner::join() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool JobAssigner::props_match(const std::vector<fleet::proto::KeyValue>& required,
                              const std::vector<fleet::proto::KeyValue>& actual) const {
    for (const auto& req : required) {
        bool found = false;
        for (const auto& act : actual) {
            if (act.key == req.key && act.value == req.value) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

std::expected<fleet::proto::PollReply, AssignError> JobAssigner::assign(const fleet::proto::Poll& poll) {
    uint64_t now = now_sec();
    std::lock_guard<std::mutex> lock(cache_mtx_);

    for (auto it = cache_.begin(); it != cache_.end(); ) {
        if (is_expired(it->creation_date, now)) {
            db_.delete_expired_jobs(now - static_cast<uint64_t>(_expiry));
            it = cache_.erase(it);
            continue;
        }

        if (!it->nodefp.empty() && it->nodefp != poll.nodefp) {
            ++it;
            continue;
        }

        if (props_match(it->task.props, poll.props)) {
            fleet::proto::PollReply reply;
            reply.task = it->task;
            reply.message = "ok";
            return reply;
        }
        ++it;
    }

    return std::unexpected(AssignError::NotEligible);
}

} // namespace fleet::jobs
