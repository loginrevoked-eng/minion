#ifndef FLEET_JOBS_LORD_HPP
#define FLEET_JOBS_LORD_HPP

#include "../proto/proto.hpp"
#include "assign.hpp"
#include "db.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace fleet::jobs {

enum class LordError {
    InvalidTask,
    NotFound,
    DbError
};

class JobLord {
public:
    explicit JobLord(fleet::jobs::db::SQLite& db, JobAssigner* assigner = nullptr);

    static std::string error_str(LordError err);

    // Create / insert new jobs
    std::expected<int64_t, LordError> decree(const fleet::proto::Task& task, uint64_t creation_date = 0);
    std::expected<std::vector<int64_t>, LordError> decree_batch(const std::vector<fleet::proto::Task>& tasks);

    // Read / inspect jobs
    std::expected<fleet::jobs::db::JobRow, LordError> inspect(int64_t id);
    std::expected<std::vector<fleet::jobs::db::JobRow>, LordError> list_all();
    std::expected<std::vector<fleet::jobs::db::JobRow>, LordError> list_by_plugin(const std::string& plugin);
    std::expected<int64_t, LordError> count();

    // Update existing job
    std::expected<void, LordError> amend(int64_t id, const fleet::proto::Task& task);

    // Delete / cleanup jobs
    std::expected<void, LordError> revoke(int64_t id);
    std::expected<int, LordError> revoke_by_plugin(const std::string& plugin);
    std::expected<int, LordError> purge_expired(uint32_t max_age_sec);
    std::expected<int, LordError> nuke();

private:
    static bool validate_task(const fleet::proto::Task& task);
    void notify_assigner();

    fleet::jobs::db::SQLite& db_;
    JobAssigner* assigner_ = nullptr;
};

} // namespace fleet::jobs

#endif // FLEET_JOBS_LORD_HPP
