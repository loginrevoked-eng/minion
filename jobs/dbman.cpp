#include "dbman.hpp"

#include <nlohmann/json.hpp>

namespace fleet::jobs::db {

namespace {

std::string serialize_args(const std::vector<std::string>& args) {
    nlohmann::json j = nlohmann::json::array();
    for (const auto& a : args) {
        j.push_back(a);
    }
    return j.dump();
}

std::string serialize_props(const std::vector<fleet::proto::KeyValue>& props) {
    nlohmann::json j = nlohmann::json::array();
    for (const auto& kv : props) {
        j.push_back({{"key", kv.key}, {"value", kv.value}});
    }
    return j.dump();
}

std::vector<fleet::proto::KeyValue> parse_props(const char* props_txt) {
    std::vector<fleet::proto::KeyValue> out;
    if (!props_txt) {
        return out;
    }

    nlohmann::json props_j = nlohmann::json::parse(props_txt, nullptr, false);
    if (props_j.is_array()) {
        for (const auto& item : props_j) {
            if (item.is_object() && item.contains("key") && item.contains("value") &&
                item["key"].is_string() && item["value"].is_string()) {
                out.push_back(fleet::proto::KeyValue{
                    item["key"].get<std::string>(),
                    item["value"].get<std::string>()
                });
            }
        }
    }
    return out;
}

JobRow parse_job_row(sqlite3_stmt* stmt) {
    JobRow row;
    row.id = sqlite3_column_int64(stmt, 0);
    row.creation_date = static_cast<uint64_t>(sqlite3_column_int64(stmt, 1));

    const auto* nodefp_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
    const auto* plugin_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
    const auto* url_txt    = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
    const auto* entry_txt  = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
    const auto* args_txt   = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
    const auto* props_txt  = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));

    row.nodefp      = nodefp_txt ? nodefp_txt : "";
    row.task.plugin = plugin_txt ? plugin_txt : "";
    row.task.url    = url_txt    ? url_txt    : "";
    row.task.entry  = entry_txt  ? entry_txt  : "";

    if (args_txt) {
        nlohmann::json args_j = nlohmann::json::parse(args_txt, nullptr, false);
        if (args_j.is_array()) {
            for (const auto& item : args_j) {
                if (item.is_string()) {
                    row.task.args.push_back(item.get<std::string>());
                }
            }
        }
    }

    row.task.props = parse_props(props_txt);
    return row;
}

NodeRow parse_node_row(sqlite3_stmt* stmt) {
    NodeRow row;
    const auto* fp_txt    = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    const auto* props_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));

    row.nodefp        = fp_txt ? fp_txt : "";
    row.props         = parse_props(props_txt);
    row.registered_at = static_cast<uint64_t>(sqlite3_column_int64(stmt, 2));
    row.last_seen     = static_cast<uint64_t>(sqlite3_column_int64(stmt, 3));
    return row;
}

} // namespace

SQLite::SQLite(std::string db_path)
    : db_path_(std::move(db_path)) {}

SQLite::~SQLite() {
    close();
}

std::string SQLite::error_str(DbError err) {
    switch (err) {
        case DbError::OpenFailed:  return "OpenFailed";
        case DbError::QueryFailed: return "QueryFailed";
        case DbError::NotOpen:     return "NotOpen";
    }
    return "Unknown";
}

std::expected<void, DbError> SQLite::open() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (db_) {
        return {};
    }

    if (sqlite3_open(db_path_.c_str(), &db_) != SQLITE_OK) {
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return std::unexpected(DbError::OpenFailed);
    }

    return {};
}

void SQLite::close() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool SQLite::is_open() {
    std::lock_guard<std::mutex> lock(mtx_);
    return db_ != nullptr;
}

std::expected<void, DbError> SQLite::init_schema() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* schema_sql =
        "CREATE TABLE IF NOT EXISTS jobs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  creation_date INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  nodefp TEXT NOT NULL DEFAULT '',"
        "  plugin TEXT NOT NULL,"
        "  url TEXT NOT NULL,"
        "  entry TEXT NOT NULL,"
        "  args_json TEXT NOT NULL DEFAULT '[]',"
        "  props_json TEXT NOT NULL DEFAULT '[]'"
        ");"
        "CREATE TABLE IF NOT EXISTS nodes ("
        "  nodefp TEXT PRIMARY KEY,"
        "  props_json TEXT NOT NULL DEFAULT '[]',"
        "  registered_at INTEGER NOT NULL,"
        "  last_seen INTEGER NOT NULL"
        ");";

    char* err_msg = nullptr;
    if (sqlite3_exec(db_, schema_sql, nullptr, nullptr, &err_msg) != SQLITE_OK) {
        if (err_msg) sqlite3_free(err_msg);
        return std::unexpected(DbError::QueryFailed);
    }

    char* alter_err = nullptr;
    if (sqlite3_exec(db_, "ALTER TABLE jobs ADD COLUMN nodefp TEXT NOT NULL DEFAULT '';", nullptr, nullptr, &alter_err) != SQLITE_OK) {
        if (alter_err) sqlite3_free(alter_err);
    }

    return {};
}
std::expected<int64_t, DbError> SQLite::insert_job(const fleet::proto::Task& task,
                                                   uint64_t creation_date,
                                                   const std::string& nodefp) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = creation_date > 0
        ? "INSERT INTO jobs (creation_date, nodefp, plugin, url, entry, args_json, props_json) VALUES (?, ?, ?, ?, ?, ?, ?);"
        : "INSERT INTO jobs (nodefp, plugin, url, entry, args_json, props_json) VALUES (?, ?, ?, ?, ?, ?);";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    std::string args_str = serialize_args(task.args);
    std::string props_str = serialize_props(task.props);

    int idx = 1;
    if (creation_date > 0) {
        sqlite3_bind_int64(stmt, idx++, static_cast<sqlite3_int64>(creation_date));
    }
    sqlite3_bind_text(stmt, idx++, nodefp.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, idx++, task.plugin.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, idx++, task.url.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, idx++, task.entry.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, idx++, args_str.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, idx++, props_str.c_str(), -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    int64_t row_id = sqlite3_last_insert_rowid(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return row_id;
}

std::expected<std::optional<JobRow>, DbError> SQLite::get_job(int64_t id) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "SELECT id, creation_date, nodefp, plugin, url, entry, args_json, props_json "
        "FROM jobs WHERE id = ? LIMIT 1;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(id));

    std::optional<JobRow> result = std::nullopt;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result = parse_job_row(stmt);
    }

    sqlite3_finalize(stmt);
    return result;
}

std::expected<std::vector<JobRow>, DbError> SQLite::fetch_jobs() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "SELECT id, creation_date, nodefp, plugin, url, entry, args_json, props_json "
        "FROM jobs ORDER BY id ASC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    std::vector<JobRow> rows;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        rows.push_back(parse_job_row(stmt));
    }

    sqlite3_finalize(stmt);
    return rows;
}

std::expected<bool, DbError> SQLite::update_job(int64_t id,
                                                const fleet::proto::Task& task,
                                                const std::string& nodefp) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "UPDATE jobs SET nodefp = ?, plugin = ?, url = ?, entry = ?, args_json = ?, props_json = ? "
        "WHERE id = ?;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    std::string args_str = serialize_args(task.args);
    std::string props_str = serialize_props(task.props);

    sqlite3_bind_text(stmt, 1, nodefp.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, task.plugin.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, task.url.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, task.entry.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, args_str.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, props_str.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(id));

    int rc = sqlite3_step(stmt);
    int changed = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return changed > 0;
}

std::expected<bool, DbError> SQLite::delete_job(int64_t id) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "DELETE FROM jobs WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(id));
    int rc = sqlite3_step(stmt);
    int deleted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return deleted > 0;
}

std::expected<int, DbError> SQLite::delete_jobs_by_plugin(const std::string& plugin) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "DELETE FROM jobs WHERE plugin = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, plugin.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    int deleted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return deleted;
}

std::expected<int, DbError> SQLite::delete_jobs_by_nodefp(const std::string& nodefp) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "DELETE FROM jobs WHERE nodefp = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, nodefp.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    int deleted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return deleted;
}

std::expected<int, DbError> SQLite::delete_expired_jobs(uint64_t cutoff_epoch_sec) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "DELETE FROM jobs WHERE creation_date <= ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(cutoff_epoch_sec));
    int rc = sqlite3_step(stmt);
    int deleted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return deleted;
}

std::expected<int, DbError> SQLite::clear_jobs() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    char* err_msg = nullptr;
    if (sqlite3_exec(db_, "DELETE FROM jobs;", nullptr, nullptr, &err_msg) != SQLITE_OK) {
        if (err_msg) sqlite3_free(err_msg);
        return std::unexpected(DbError::QueryFailed);
    }

    return sqlite3_changes(db_);
}

std::expected<int64_t, DbError> SQLite::count_jobs() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "SELECT COUNT(*) FROM jobs;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    int64_t total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        total = sqlite3_column_int64(stmt, 0);
    }

    sqlite3_finalize(stmt);
    return total;
}
std::expected<void, DbError> SQLite::upsert_node(const NodeRow& node) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "INSERT INTO nodes (nodefp, props_json, registered_at, last_seen) "
        "VALUES (?, ?, ?, ?) "
        "ON CONFLICT(nodefp) DO UPDATE SET "
        "  props_json = excluded.props_json, "
        "  last_seen = excluded.last_seen;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    std::string props_str = serialize_props(node.props);

    sqlite3_bind_text(stmt, 1, node.nodefp.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, props_str.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(node.registered_at));
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(node.last_seen));

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return {};
}

std::expected<bool, DbError> SQLite::update_node_last_seen(const std::string& nodefp, uint64_t ts) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "UPDATE nodes SET last_seen = ? WHERE nodefp = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(ts));
    sqlite3_bind_text(stmt, 2, nodefp.c_str(), -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    int changed = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return changed > 0;
}

std::expected<bool, DbError> SQLite::node_exists(const std::string& nodefp) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "SELECT 1 FROM nodes WHERE nodefp = ? LIMIT 1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, nodefp.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_ROW) {
        return true;
    }
    if (rc == SQLITE_DONE) {
        return false;
    }
    return std::unexpected(DbError::QueryFailed);
}

std::expected<std::optional<NodeRow>, DbError> SQLite::get_node(const std::string& nodefp) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "SELECT nodefp, props_json, registered_at, last_seen "
        "FROM nodes WHERE nodefp = ? LIMIT 1;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, nodefp.c_str(), -1, SQLITE_TRANSIENT);

    std::optional<NodeRow> result = std::nullopt;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result = parse_node_row(stmt);
    }

    sqlite3_finalize(stmt);
    return result;
}

std::expected<std::vector<NodeRow>, DbError> SQLite::fetch_all_nodes() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "SELECT nodefp, props_json, registered_at, last_seen "
        "FROM nodes ORDER BY last_seen DESC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    std::vector<NodeRow> rows;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        rows.push_back(parse_node_row(stmt));
    }

    sqlite3_finalize(stmt);
    return rows;
}

std::expected<std::vector<NodeRow>, DbError> SQLite::fetch_nodes_since(uint64_t min_last_seen) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql =
        "SELECT nodefp, props_json, registered_at, last_seen "
        "FROM nodes WHERE last_seen >= ? ORDER BY last_seen DESC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(min_last_seen));

    std::vector<NodeRow> rows;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        rows.push_back(parse_node_row(stmt));
    }

    sqlite3_finalize(stmt);
    return rows;
}

std::expected<int64_t, DbError> SQLite::count_nodes() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "SELECT COUNT(*) FROM nodes;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    int64_t total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        total = sqlite3_column_int64(stmt, 0);
    }

    sqlite3_finalize(stmt);
    return total;
}

std::expected<bool, DbError> SQLite::delete_node(const std::string& nodefp) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "DELETE FROM nodes WHERE nodefp = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, nodefp.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    int deleted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return deleted > 0;
}

std::expected<int, DbError> SQLite::delete_nodes_before(uint64_t cutoff_ts) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    const char* sql = "DELETE FROM nodes WHERE last_seen < ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(DbError::QueryFailed);
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(cutoff_ts));
    int rc = sqlite3_step(stmt);
    int deleted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(DbError::QueryFailed);
    }

    return deleted;
}

std::expected<int, DbError> SQLite::clear_nodes() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(DbError::NotOpen);
    }

    char* err_msg = nullptr;
    if (sqlite3_exec(db_, "DELETE FROM nodes;", nullptr, nullptr, &err_msg) != SQLITE_OK) {
        if (err_msg) sqlite3_free(err_msg);
        return std::unexpected(DbError::QueryFailed);
    }

    return sqlite3_changes(db_);
}

} // namespace fleet::jobs::db
