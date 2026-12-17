#ifndef STORE_HPP
#define STORE_HPP

#include "../proto/proto.hpp"

#include <expected>
#include <mutex>
#include <optional>
#include <sqlite3.h>
#include <string>
#include <vector>

namespace fleet::jobs::Intern {

enum class StoreError {
    OpenFailed,
    QueryFailed,
    NotOpen,
};

struct NodeRegistration {
    std::string nodefp;
    std::vector<fleet::proto::KeyValue> props;
    uint64_t registered_at = 0;
};

class LocalStore {
public:
    explicit LocalStore(std::string db_path);
    ~LocalStore();

    std::expected<void, StoreError> open();
    void close();
    bool is_open();

    // Registration persistence
    bool is_registered();
    std::expected<void, StoreError> save_registration(const std::string& nodefp,
                                                      const std::vector<fleet::proto::KeyValue>& props);
    std::expected<std::optional<NodeRegistration>, StoreError> load_registration();

    // Job deduplication & persistence
    std::expected<bool, StoreError> record_if_new(const fleet::proto::Task& task);
    std::expected<std::vector<fleet::proto::Task>, StoreError> load_all();

    static std::string error_str(StoreError err);

private:
    std::string db_path_;
    sqlite3* db_ = nullptr;
    std::mutex mtx_;
};

} // namespace fleet::jobs::Intern

#endif // STORE_HPP
