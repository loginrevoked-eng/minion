#include "lord.hpp"

#include <chrono>

namespace fleet::jobs {

JobLord::JobLord(fleet::jobs::db::SQLite& db, JobAssigner* assigner)
    : db_(db), assigner_(assigner) {}

std::string JobLord::error_str(LordError err) {
    switch (err) {
        case LordError::InvalidTask: return "InvalidTask";
        case LordError::NotFound:    return "NotFound";
        case LordError::DbError:     return "DbError";
    }
    return "Unknown";
}

bool JobLord::validate_task(const fleet::proto::Task& task) {
    return !task.plugin.empty() && !task.entry.empty();
}

void JobLord::notify_assigner() {
    if (assigner_) {
        assigner_->sync();
    }
}

std::expected<int64_t, LordError> JobLord::decree(const fleet::proto::Task& task, uint64_t creation_date) {
    if (!validate_task(task)) {
        return std::unexpected(LordError::InvalidTask);
    }

    auto res = db_.insert_job(task, creation_date);
    if (!res) {
        return std::unexpected(LordError::DbError);
    }

    notify_assigner();
    return *res;
}

std::expected<std::vector<int64_t>, LordError> JobLord::decree_batch(const std::vector<fleet::proto::Task>& tasks) {
    for (const auto& t : tasks) {
        if (!validate_task(t)) {
            return std::unexpected(LordError::InvalidTask);
        }
    }

    std::vector<int64_t> ids;
    ids.reserve(tasks.size());

    for (const auto& t : tasks) {
        auto res = db_.insert_job(t, 0);
        if (!res) {
            return std::unexpected(LordError::DbError);
        }
        ids.push_back(*res);
    }

    notify_assigner();
    return ids;
}

std::expected<fleet::jobs::db::JobRow, LordError> JobLord::inspect(int64_t id) {
    auto res = db_.get_job(id);
    if (!res) {
        return std::unexpected(LordError::DbError);
    }
    if (!*res) {
        return std::unexpected(LordError::NotFound);
    }
    return std::move(**res);
}

std::expected<std::vector<fleet::jobs::db::JobRow>, LordError> JobLord::list_all() {
    auto res = db_.fetch_jobs();
    if (!res) {
        return std::unexpected(LordError::DbError);
    }
    return *res;
}

std::expected<std::vector<fleet::jobs::db::JobRow>, LordError> JobLord::list_by_plugin(const std::string& plugin) {
    auto res = db_.fetch_jobs();
    if (!res) {
        return std::unexpected(LordError::DbError);
    }

    std::vector<fleet::jobs::db::JobRow> filtered;
    for (auto& row : *res) {
        if (row.task.plugin == plugin) {
            filtered.push_back(std::move(row));
        }
    }
    return filtered;
}

std::expected<int64_t, LordError> JobLord::count() {
    auto res = db_.count_jobs();
    if (!res) {
        return std::unexpected(LordError::DbError);
    }
    return *res;
}

std::expected<void, LordError> JobLord::amend(int64_t id, const fleet::proto::Task& task) {
    if (!validate_task(task)) {
        return std::unexpected(LordError::InvalidTask);
    }

    auto res = db_.update_job(id, task);
    if (!res) {
        return std::unexpected(LordError::DbError);
    }
    if (!*res) {
        return std::unexpected(LordError::NotFound);
    }

    notify_assigner();
    return {};
}

std::expected<void, LordError> JobLord::revoke(int64_t id) {
    auto res = db_.delete_job(id);
    if (!res) {
        return std::unexpected(LordError::DbError);
    }
    if (!*res) {
        return std::unexpected(LordError::NotFound);
    }

    notify_assigner();
    return {};
}

std::expected<int, LordError> JobLord::revoke_by_plugin(const std::string& plugin) {
    auto res = db_.delete_jobs_by_plugin(plugin);
    if (!res) {
        return std::unexpected(LordError::DbError);
    }

    notify_assigner();
    return *res;
}

std::expected<int, LordError> JobLord::purge_expired(uint32_t max_age_sec) {
    using namespace std::chrono;
    uint64_t now = static_cast<uint64_t>(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
    uint64_t cutoff = (now >= max_age_sec) ? (now - max_age_sec) : 0;

    auto res = db_.delete_expired_jobs(cutoff);
    if (!res) {
        return std::unexpected(LordError::DbError);
    }

    notify_assigner();
    return *res;
}

std::expected<int, LordError> JobLord::nuke() {
    auto res = db_.clear_jobs();
    if (!res) {
        return std::unexpected(LordError::DbError);
    }

    notify_assigner();
    return *res;
}

} // namespace fleet::jobs
