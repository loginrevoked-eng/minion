#ifndef FLEET_JOBS_MASTER_REG_HPP
#define FLEET_JOBS_MASTER_REG_HPP

#include "../proto/proto.hpp"
#include "../jobs/dbman.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace fleet::jobs::Master {

enum class RegistryError {
    StoreError,
    InvalidNode,
    NotFound
};

struct NodeRecord {
    std::string nodefp;
    std::vector<fleet::proto::KeyValue> props;
    uint64_t registered_at = 0;
    uint64_t last_seen = 0;
};

// Backend-agnostic storage interface
class IRegistryStore {
public:
    virtual ~IRegistryStore() = default;

    virtual std::expected<void, RegistryError> upsert_node(const NodeRecord& record) = 0;
    virtual std::expected<bool, RegistryError> update_last_seen(const std::string& nodefp, uint64_t ts) = 0;
    virtual std::expected<bool, RegistryError> node_exists(const std::string& nodefp) = 0;
    virtual std::expected<std::optional<NodeRecord>, RegistryError> get_node(const std::string& nodefp) = 0;
    virtual std::expected<std::vector<NodeRecord>, RegistryError> fetch_all_nodes() = 0;
    virtual std::expected<std::vector<NodeRecord>, RegistryError> fetch_nodes_since(uint64_t min_last_seen) = 0;
    virtual std::expected<int64_t, RegistryError> count_nodes() = 0;
    virtual std::expected<bool, RegistryError> delete_node(const std::string& nodefp) = 0;
    virtual std::expected<int, RegistryError> delete_nodes_before(uint64_t cutoff_ts) = 0;
    virtual std::expected<int, RegistryError> clear_nodes() = 0;
};

// Adapter wrapping fleet::jobs::db::SQLite
class SqliteRegistryStore final : public IRegistryStore {
public:
    explicit SqliteRegistryStore(fleet::jobs::db::SQLite& db);

    std::expected<void, RegistryError> upsert_node(const NodeRecord& record) override;
    std::expected<bool, RegistryError> update_last_seen(const std::string& nodefp, uint64_t ts) override;
    std::expected<bool, RegistryError> node_exists(const std::string& nodefp) override;
    std::expected<std::optional<NodeRecord>, RegistryError> get_node(const std::string& nodefp) override;
    std::expected<std::vector<NodeRecord>, RegistryError> fetch_all_nodes() override;
    std::expected<std::vector<NodeRecord>, RegistryError> fetch_nodes_since(uint64_t min_last_seen) override;
    std::expected<int64_t, RegistryError> count_nodes() override;
    std::expected<bool, RegistryError> delete_node(const std::string& nodefp) override;
    std::expected<int, RegistryError> delete_nodes_before(uint64_t cutoff_ts) override;
    std::expected<int, RegistryError> clear_nodes() override;

private:
    fleet::jobs::db::SQLite& db_;
};

// Backend-agnostic node registry manager
class Registry {
public:
    explicit Registry(IRegistryStore& store);

    static std::string error_str(RegistryError err);

    std::expected<fleet::proto::RegisterReply, RegistryError> register_node(
        const fleet::proto::Register& req
    );

    std::expected<void, RegistryError> heartbeat(const std::string& nodefp);

    std::expected<bool, RegistryError> exists(const std::string& nodefp);
    std::expected<NodeRecord, RegistryError> get(const std::string& nodefp);
    std::expected<std::vector<NodeRecord>, RegistryError> list_all();
    std::expected<std::vector<NodeRecord>, RegistryError> list_active(uint32_t max_idle_sec);
    std::expected<int64_t, RegistryError> count();

    std::expected<void, RegistryError> remove(const std::string& nodefp);
    std::expected<int, RegistryError> purge_stale(uint32_t max_idle_sec);
    std::expected<int, RegistryError> clear();

private:
    static uint64_t now_sec();

    IRegistryStore& store_;
};

} // namespace fleet::jobs::Master

#endif // FLEET_JOBS_MASTER_REG_HPP
