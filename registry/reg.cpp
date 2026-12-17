#include "reg.hpp"

#include <chrono>

namespace fleet::jobs::Master {

namespace {

NodeRecord from_db_row(fleet::jobs::db::NodeRow&& row) {
    NodeRecord rec;
    rec.nodefp        = std::move(row.nodefp);
    rec.props         = std::move(row.props);
    rec.registered_at = row.registered_at;
    rec.last_seen     = row.last_seen;
    return rec;
}

fleet::jobs::db::NodeRow to_db_row(const NodeRecord& rec) {
    fleet::jobs::db::NodeRow row;
    row.nodefp        = rec.nodefp;
    row.props         = rec.props;
    row.registered_at = rec.registered_at;
    row.last_seen     = rec.last_seen;
    return row;
}

} // namespace

// --- SqliteRegistryStore ---

SqliteRegistryStore::SqliteRegistryStore(fleet::jobs::db::SQLite& db)
    : db_(db) {}

std::expected<void, RegistryError> SqliteRegistryStore::upsert_node(const NodeRecord& record) {
    auto res = db_.upsert_node(to_db_row(record));
    if (!res) return std::unexpected(RegistryError::StoreError);
    return {};
}

std::expected<bool, RegistryError> SqliteRegistryStore::update_last_seen(const std::string& nodefp, uint64_t ts) {
    auto res = db_.update_node_last_seen(nodefp, ts);
    if (!res) return std::unexpected(RegistryError::StoreError);
    return *res;
}

std::expected<bool, RegistryError> SqliteRegistryStore::node_exists(const std::string& nodefp) {
    auto res = db_.node_exists(nodefp);
    if (!res) return std::unexpected(RegistryError::StoreError);
    return *res;
}

std::expected<std::optional<NodeRecord>, RegistryError> SqliteRegistryStore::get_node(const std::string& nodefp) {
    auto res = db_.get_node(nodefp);
    if (!res) return std::unexpected(RegistryError::StoreError);
    if (!*res) return std::nullopt;
    return from_db_row(std::move(**res));
}

std::expected<std::vector<NodeRecord>, RegistryError> SqliteRegistryStore::fetch_all_nodes() {
    auto res = db_.fetch_all_nodes();
    if (!res) return std::unexpected(RegistryError::StoreError);

    std::vector<NodeRecord> out;
    out.reserve(res->size());
    for (auto& row : *res) {
        out.push_back(from_db_row(std::move(row)));
    }
    return out;
}

std::expected<std::vector<NodeRecord>, RegistryError> SqliteRegistryStore::fetch_nodes_since(uint64_t min_last_seen) {
    auto res = db_.fetch_nodes_since(min_last_seen);
    if (!res) return std::unexpected(RegistryError::StoreError);

    std::vector<NodeRecord> out;
    out.reserve(res->size());
    for (auto& row : *res) {
        out.push_back(from_db_row(std::move(row)));
    }
    return out;
}

std::expected<int64_t, RegistryError> SqliteRegistryStore::count_nodes() {
    auto res = db_.count_nodes();
    if (!res) return std::unexpected(RegistryError::StoreError);
    return *res;
}

std::expected<bool, RegistryError> SqliteRegistryStore::delete_node(const std::string& nodefp) {
    auto res = db_.delete_node(nodefp);
    if (!res) return std::unexpected(RegistryError::StoreError);
    return *res;
}

std::expected<int, RegistryError> SqliteRegistryStore::delete_nodes_before(uint64_t cutoff_ts) {
    auto res = db_.delete_nodes_before(cutoff_ts);
    if (!res) return std::unexpected(RegistryError::StoreError);
    return *res;
}

std::expected<int, RegistryError> SqliteRegistryStore::clear_nodes() {
    auto res = db_.clear_nodes();
    if (!res) return std::unexpected(RegistryError::StoreError);
    return *res;
}

// --- Registry ---

Registry::Registry(IRegistryStore& store)
    : store_(store) {}

std::string Registry::error_str(RegistryError err) {
    switch (err) {
        case RegistryError::StoreError:  return "StoreError";
        case RegistryError::InvalidNode: return "InvalidNode";
        case RegistryError::NotFound:    return "NotFound";
    }
    return "Unknown";
}

uint64_t Registry::now_sec() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<seconds>(system_clock::now().time_since_epoch()).count()
    );
}

std::expected<fleet::proto::RegisterReply, RegistryError> Registry::register_node(
    const fleet::proto::Register& req) {
    if (req.nodefp.empty()) {
        return std::unexpected(RegistryError::InvalidNode);
    }

    uint64_t now = now_sec();

    NodeRecord rec;
    rec.nodefp        = req.nodefp;
    rec.props         = req.props;
    rec.registered_at = now;
    rec.last_seen     = now;

    if (auto res = store_.upsert_node(rec); !res) {
        return std::unexpected(res.error());
    }

    fleet::proto::RegisterReply reply;
    reply.nodefp = req.nodefp;
    reply.props  = req.props;
    return reply;
}

std::expected<void, RegistryError> Registry::heartbeat(const std::string& nodefp) {
    if (nodefp.empty()) {
        return std::unexpected(RegistryError::InvalidNode);
    }

    auto res = store_.update_last_seen(nodefp, now_sec());
    if (!res) {
        return std::unexpected(res.error());
    }
    if (!*res) {
        return std::unexpected(RegistryError::NotFound);
    }
    return {};
}

std::expected<bool, RegistryError> Registry::exists(const std::string& nodefp) {
    if (nodefp.empty()) {
        return std::unexpected(RegistryError::InvalidNode);
    }
    return store_.node_exists(nodefp);
}

std::expected<NodeRecord, RegistryError> Registry::get(const std::string& nodefp) {
    if (nodefp.empty()) {
        return std::unexpected(RegistryError::InvalidNode);
    }

    auto res = store_.get_node(nodefp);
    if (!res) {
        return std::unexpected(res.error());
    }
    if (!*res) {
        return std::unexpected(RegistryError::NotFound);
    }
    return std::move(**res);
}

std::expected<std::vector<NodeRecord>, RegistryError> Registry::list_all() {
    return store_.fetch_all_nodes();
}

std::expected<std::vector<NodeRecord>, RegistryError> Registry::list_active(uint32_t max_idle_sec) {
    uint64_t now = now_sec();
    uint64_t cutoff = (now >= max_idle_sec) ? (now - max_idle_sec) : 0;
    return store_.fetch_nodes_since(cutoff);
}

std::expected<int64_t, RegistryError> Registry::count() {
    return store_.count_nodes();
}

std::expected<void, RegistryError> Registry::remove(const std::string& nodefp) {
    if (nodefp.empty()) {
        return std::unexpected(RegistryError::InvalidNode);
    }

    auto res = store_.delete_node(nodefp);
    if (!res) {
        return std::unexpected(res.error());
    }
    if (!*res) {
        return std::unexpected(RegistryError::NotFound);
    }
    return {};
}

std::expected<int, RegistryError> Registry::purge_stale(uint32_t max_idle_sec) {
    uint64_t now = now_sec();
    uint64_t cutoff = (now >= max_idle_sec) ? (now - max_idle_sec) : 0;
    return store_.delete_nodes_before(cutoff);
}

std::expected<int, RegistryError> Registry::clear() {
    return store_.clear_nodes();
}

} // namespace fleet::jobs::Master
