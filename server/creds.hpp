#ifndef FLEET_JOBS_MASTER_CREDS_HPP
#define FLEET_JOBS_MASTER_CREDS_HPP

#include <atomic>
#include <expected>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fleet::jobs::Master {

enum class CredError {
    IoFailed,
    WatchFailed,
    InvalidUser,
    AlreadyExists,
    NotFound,
    Unauthorized
};

struct CredEntry {
    std::string username;
    std::string password;
    std::string token;
};

class CredStore {
public:
    using ReloadCallback = std::function<void(bool ok)>;

    explicit CredStore(std::string cred_ini_file);
    ~CredStore();

    CredStore(const CredStore&) = delete;
    CredStore& operator=(const CredStore&) = delete;

    static std::string error_str(CredError err);

    std::expected<void, CredError> load();
    std::expected<void, CredError> save();

    void set_on_reload(ReloadCallback cb);
    std::expected<void, CredError> start_watch();
    void stop_watch();

    std::expected<void, CredError> add_user(const std::string& username,
                                            const std::string& password,
                                            const std::string& token = "");
    std::expected<void, CredError> update_password(const std::string& username,
                                                   const std::string& new_password);
    std::expected<void, CredError> set_token(const std::string& username,
                                             const std::string& new_token);
    std::expected<void, CredError> remove_user(const std::string& username);

    std::expected<void, CredError> verify_password(const std::string& username,
                                                   const std::string& password);
    std::expected<std::string, CredError> verify_token(const std::string& token);

    bool empty();
    std::size_t count();
    std::vector<std::string> list_users();

private:
    std::expected<void, CredError> save_locked();
    void watch_loop(int inotify_fd, int watch_wd, std::string target_name);

    std::string _credinifile;
    std::unordered_map<std::string, CredEntry> entries_;
    std::mutex mtx_;

    std::mutex cb_mtx_;
    ReloadCallback on_reload_;

    std::atomic<bool> watch_stop_{true};
    std::atomic<bool> self_writing_{false};
    std::thread watch_thread_;
};

} // namespace fleet::jobs::Master

#endif // FLEET_JOBS_MASTER_CREDS_HPP
