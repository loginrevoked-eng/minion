#pragma once

#include "../proto/proto.hpp"
#include "dbman.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <expected>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fleet::jobs {

enum class AssignError {
    NotEligible,
};

class JobAssigner {
public:
    JobAssigner(fleet::jobs::db::SQLite& db,
                uint64_t poll_interval_ms = 1000,
                uint32_t expiry_sec = 0);
    ~JobAssigner();

    void start();
    void stop();
    void join();

    std::expected<void, fleet::jobs::db::DbError> sync();
    std::expected<fleet::proto::PollReply, AssignError> assign(const fleet::proto::Poll& poll);

    static std::string error_str(AssignError err);

private:
    bool props_match(const std::vector<fleet::proto::KeyValue>& required,
                     const std::vector<fleet::proto::KeyValue>& actual) const;
    bool is_expired(uint64_t creation_date, uint64_t now) const;
    uint64_t now_sec() const;

    fleet::jobs::db::SQLite& db_;
    uint64_t interval_ms_;
    uint32_t _expiry;

    std::mutex cache_mtx_;
    std::vector<fleet::jobs::db::JobRow> cache_;

    std::thread thread_;
    std::mutex stop_mtx_;
    std::condition_variable stop_cv_;
    std::atomic<bool> stop_{true};
};

} // namespace fleet::jobs
