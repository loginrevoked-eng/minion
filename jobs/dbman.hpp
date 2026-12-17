#ifndef FLEET_JOBS_DB_HPP
#define FLEET_JOBS_DB_HPP

#include "../proto/proto.hpp"

#include <cstdint>
#include <expected>
#include <mutex>
#include <optional>
#include <sqlite3.h>
#include <string>
#include <vector>

namespace fleet::jobs::db {

enum class DbError {
    OpenFailed,
    QueryFailed,
    NotOpen
};

struct JobRow {
    int64_t id = 0;
    uint64_t creation_date = 0;
    std::string nodefp;
    fleet::proto::Task task;
};

struct NodeRow {
    std::string nodefp;
    std::vector<fleet::proto::KeyValue> props;
    uint64_t registered_at = 0;
    uint64_t last_seen = 0;
};

class SQLite {
public:
    explicit SQLite(std::string db_path);
    ~SQLite();

    SQLite(const SQLite&) = delete;
    SQLite& operator=(const SQLite&) = delete;

    static std::string error_str(DbError err);

    std::expected<void, DbError> open();
    void close();
    bool is_open();

    std::expected<void, DbError> init_schema();

    // --- Jobs API ---
    std::expected<int64_t, DbError> insert_job(const fleet::proto::Task& task,
                                               uint64_t creation_date = 0,
                                               const std::string& nodefp = "");
    std::expected<std::optional<JobRow>, DbError> get_job(int64_t id);
    std::expected<std::vector<JobRow>, DbError> fetch_jobs();
    std::expected<bool, DbError> update_job(int64_t id,
                                            const fleet::proto::Task& task,
                                            const std::string& nodefp = "");
    std::expected<bool, DbError> delete_job(int64_t id);
    std::expected<int, DbError> delete_jobs_by_plugin(const std::string& plugin);
    std::expected<int, DbError> delete_jobs_by_nodefp(const std::string& nodefp);
    std::expected<int, DbError> delete_expired_jobs(uint64_t cutoff_epoch_sec);
    std::expected<int, DbError> clear_jobs();
    std::expected<int64_t, DbError> count_jobs();

    // --- Node Registry API ---
    std::expected<void, DbError> upsert_node(const NodeRow& node);
    std::expected<bool, DbError> update_node_last_seen(const std::string& nodefp, uint64_t ts);
    std::expected<bool, DbError> node_exists(const std::string& nodefp);
    std::expected<std::optional<NodeRow>, DbError> get_node(const std::string& nodefp);
    std::expected<std::vector<NodeRow>, DbError> fetch_all_nodes();
    std::expected<std::vector<NodeRow>, DbError> fetch_nodes_since(uint64_t min_last_seen);
    std::expected<int64_t, DbError> count_nodes();
    std::expected<bool, DbError> delete_node(const std::string& nodefp);
    std::expected<int, DbError> delete_nodes_before(uint64_t cutoff_ts);
    std::expected<int, DbError> clear_nodes();

private:
    std::string db_path_;
    sqlite3* db_ = nullptr;
    std::mutex mtx_;
};

} // namespace fleet::jobs::db

#endif // FLEET_JOBS_DB_HPP
