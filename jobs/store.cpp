#include "store.hpp"

namespace fleet::jobs::Intern {

LocalStore::LocalStore(std::string db_path)
    : db_path_(std::move(db_path)) {}

LocalStore::~LocalStore() {
    close();
}

std::string LocalStore::error_str(StoreError err) {
    switch (err) {
        case StoreError::OpenFailed:  return "OpenFailed";
        case StoreError::QueryFailed: return "QueryFailed";
        case StoreError::NotOpen:     return "NotOpen";
    }
    return "Unknown";
}

std::expected<void, StoreError> LocalStore::open() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (db_) {
        return {};
    }

    if (sqlite3_open(db_path_.c_str(), &db_) != SQLITE_OK) {
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return std::unexpected(StoreError::OpenFailed);
    }

    const char* schema_sql =
        "CREATE TABLE IF NOT EXISTS node_registration ("
        "  id INTEGER PRIMARY KEY CHECK (id = 1),"
        "  nodefp TEXT NOT NULL,"
        "  props_json TEXT NOT NULL,"
        "  registered_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"
        ");"
        "CREATE TABLE IF NOT EXISTS assigned_jobs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  assigned_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),"
        "  plugin TEXT NOT NULL,"
        "  url TEXT NOT NULL,"
        "  entry TEXT NOT NULL,"
        "  args_json TEXT NOT NULL,"
        "  props_json TEXT NOT NULL,"
        "  UNIQUE(plugin, url, entry, args_json, props_json)"
        ");";

    char* err_msg = nullptr;
    if (sqlite3_exec(db_, schema_sql, nullptr, nullptr, &err_msg) != SQLITE_OK) {
        if (err_msg) sqlite3_free(err_msg);
        sqlite3_close(db_);
        db_ = nullptr;
        return std::unexpected(StoreError::QueryFailed);
    }

    return {};
}

void LocalStore::close() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool LocalStore::is_open() {
    std::lock_guard<std::mutex> lock(mtx_);
    return db_ != nullptr;
}

bool LocalStore::is_registered() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return false;
    }

    const char* sql = "SELECT COUNT(*) FROM node_registration WHERE id = 1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    bool registered = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        registered = sqlite3_column_int(stmt, 0) > 0;
    }

    sqlite3_finalize(stmt);
    return registered;
}

std::expected<void, StoreError> LocalStore::save_registration(
    const std::string& nodefp,
    const std::vector<fleet::proto::KeyValue>& props
) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(StoreError::NotOpen);
    }

    nlohmann::json props_arr = nlohmann::json::array();
    for (const auto& kv : props) {
        props_arr.push_back({{"key", kv.key}, {"value", kv.value}});
    }
    std::string props_str = props_arr.dump();

    const char* sql =
        "INSERT OR REPLACE INTO node_registration (id, nodefp, props_json, registered_at) "
        "VALUES (1, ?, ?, strftime('%s', 'now'));";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(StoreError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, nodefp.c_str(),    -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, props_str.c_str(), -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(StoreError::QueryFailed);
    }

    return {};
}

std::expected<std::optional<NodeRegistration>, StoreError> LocalStore::load_registration() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(StoreError::NotOpen);
    }

    const char* sql =
        "SELECT nodefp, props_json, registered_at "
        "FROM node_registration WHERE id = 1;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(StoreError::QueryFailed);
    }

    std::optional<NodeRegistration> out;

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        NodeRegistration reg;
        const auto* nodefp_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        const auto* props_txt  = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        reg.registered_at      = static_cast<uint64_t>(sqlite3_column_int64(stmt, 2));
        reg.nodefp             = nodefp_txt ? nodefp_txt : "";

        if (props_txt) {
            nlohmann::json props_j = nlohmann::json::parse(props_txt, nullptr, false);
            if (props_j.is_array()) {
                for (const auto& item : props_j) {
                    if (item.is_object() && item.contains("key") && item.contains("value") &&
                        item["key"].is_string() && item["value"].is_string()) {
                        reg.props.push_back(fleet::proto::KeyValue{
                            item["key"].get<std::string>(),
                            item["value"].get<std::string>()
                        });
                    }
                }
            }
        }

        out = std::move(reg);
    }

    sqlite3_finalize(stmt);
    return out;
}

std::expected<bool, StoreError> LocalStore::record_if_new(const fleet::proto::Task& task) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(StoreError::NotOpen);
    }

    nlohmann::json j = task.to_json();
    std::string args_str  = j["args"].dump();
    std::string props_str = j["props"].dump();

    const char* sql =
        "INSERT OR IGNORE INTO assigned_jobs (plugin, url, entry, args_json, props_json) "
        "VALUES (?, ?, ?, ?, ?);";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(StoreError::QueryFailed);
    }

    sqlite3_bind_text(stmt, 1, task.plugin.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, task.url.c_str(),    -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, task.entry.c_str(),  -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, args_str.c_str(),    -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, props_str.c_str(),   -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    int inserted = sqlite3_changes(db_);
    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        return std::unexpected(StoreError::QueryFailed);
    }

    return inserted > 0;
}

std::expected<std::vector<fleet::proto::Task>, StoreError> LocalStore::load_all() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        return std::unexpected(StoreError::NotOpen);
    }

    const char* sql =
        "SELECT plugin, url, entry, args_json, props_json "
        "FROM assigned_jobs ORDER BY id ASC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return std::unexpected(StoreError::QueryFailed);
    }

    std::vector<fleet::proto::Task> tasks;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        fleet::proto::Task t;
        const auto* plugin_txt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        const auto* url_txt    = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        const auto* entry_txt  = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        const auto* args_txt   = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        const auto* props_txt  = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));

        t.plugin = plugin_txt ? plugin_txt : "";
        t.url    = url_txt    ? url_txt    : "";
        t.entry  = entry_txt  ? entry_txt  : "";

        if (args_txt) {
            nlohmann::json args_j = nlohmann::json::parse(args_txt, nullptr, false);
            if (args_j.is_array()) {
                for (const auto& item : args_j) {
                    if (item.is_string()) {
                        t.args.push_back(item.get<std::string>());
                    }
                }
            }
        }

        if (props_txt) {
            nlohmann::json props_j = nlohmann::json::parse(props_txt, nullptr, false);
            if (props_j.is_array()) {
                for (const auto& item : props_j) {
                    if (item.is_object() && item.contains("key") && item.contains("value") &&
                        item["key"].is_string() && item["value"].is_string()) {
                        t.props.push_back(fleet::proto::KeyValue{
                            item["key"].get<std::string>(),
                            item["value"].get<std::string>()
                        });
                    }
                }
            }
        }

        tasks.push_back(std::move(t));
    }

    sqlite3_finalize(stmt);
    return tasks;
}

} // namespace fleet::jobs::Intern
