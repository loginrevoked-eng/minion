#include "creds.hpp"

#include <cerrno>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>

namespace fleet::jobs::Master {

namespace {

std::vector<std::string> split_colon(const std::string& line) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        auto pos = line.find(':', start);
        if (pos == std::string::npos) {
            parts.push_back(line.substr(start));
            break;
        }
        parts.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

} // namespace

CredStore::CredStore(std::string cred_ini_file)
    : _credinifile(std::move(cred_ini_file)) {}

CredStore::~CredStore() {
    stop_watch();
}

std::string CredStore::error_str(CredError err) {
    switch (err) {
        case CredError::IoFailed:      return "IoFailed";
        case CredError::WatchFailed:   return "WatchFailed";
        case CredError::InvalidUser:   return "InvalidUser";
        case CredError::AlreadyExists: return "AlreadyExists";
        case CredError::NotFound:      return "NotFound";
        case CredError::Unauthorized:  return "Unauthorized";
    }
    return "Unknown";
}

std::expected<void, CredError> CredStore::load() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (_credinifile.empty()) {
        return {};
    }

    std::ifstream ifs(_credinifile);
    if (!ifs) {
        return std::unexpected(CredError::IoFailed);
    }

    std::unordered_map<std::string, CredEntry> loaded;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }

        auto parts = split_colon(line);
        if (parts.size() < 2 || parts[0].empty()) {
            continue;
        }

        CredEntry entry;
        entry.username = parts[0];
        entry.password = parts[1];
        entry.token    = (parts.size() >= 3) ? parts[2] : "";
        loaded[entry.username] = std::move(entry);
    }

    entries_ = std::move(loaded);
    return {};
}

std::expected<void, CredError> CredStore::save() {
    std::lock_guard<std::mutex> lock(mtx_);
    return save_locked();
}

std::expected<void, CredError> CredStore::save_locked() {
    if (_credinifile.empty()) {
        return {};
    }

    self_writing_.store(true);
    std::ofstream ofs(_credinifile, std::ios::trunc);
    if (!ofs) {
        self_writing_.store(false);
        return std::unexpected(CredError::IoFailed);
    }

    for (const auto& [user, entry] : entries_) {
        ofs << entry.username << ':'
            << entry.password << ':'
            << entry.token << '\n';
    }

    ofs.flush();
    bool ok = ofs.good();
    ofs.close();
    self_writing_.store(false);

    if (!ok) {
        return std::unexpected(CredError::IoFailed);
    }
    return {};
}

void CredStore::set_on_reload(ReloadCallback cb) {
    std::lock_guard<std::mutex> lock(cb_mtx_);
    on_reload_ = std::move(cb);
}

std::expected<void, CredError> CredStore::start_watch() {
    if (_credinifile.empty()) {
        return std::unexpected(CredError::WatchFailed);
    }

    if (!watch_stop_.load()) {
        return {};
    }
    if (watch_thread_.joinable()) {
        watch_thread_.join();
    }

    std::filesystem::path target_path = std::filesystem::weakly_canonical(_credinifile);
    std::filesystem::path parent_dir = target_path.parent_path();
    if (parent_dir.empty()) {
        parent_dir = ".";
    }
    std::string target_name = target_path.filename().string();

    int inotify_fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotify_fd < 0) {
        return std::unexpected(CredError::WatchFailed);
    }

    uint32_t mask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_MODIFY;
    int watch_wd = ::inotify_add_watch(inotify_fd, parent_dir.c_str(), mask);
    if (watch_wd < 0) {
        ::close(inotify_fd);
        return std::unexpected(CredError::WatchFailed);
    }

    watch_stop_.store(false);
    watch_thread_ = std::thread(&CredStore::watch_loop, this, inotify_fd, watch_wd, std::move(target_name));
    return {};
}

void CredStore::stop_watch() {
    watch_stop_.store(true);
    if (watch_thread_.joinable()) {
        watch_thread_.join();
    }
}

void CredStore::watch_loop(int inotify_fd, int watch_wd, std::string target_name) {
    alignas(struct inotify_event) char buf[4096];

    struct pollfd pfd{};
    pfd.fd = inotify_fd;
    pfd.events = POLLIN;

    while (!watch_stop_.load()) {
        int prc = ::poll(&pfd, 1, 250);
        if (prc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (prc == 0 || !(pfd.revents & POLLIN)) {
            continue;
        }

        bool should_reload = false;
        while (true) {
            ssize_t len = ::read(inotify_fd, buf, sizeof(buf));
            if (len <= 0) {
                break;
            }

            const char* ptr = buf;
            while (ptr < buf + len) {
                const auto* ev = reinterpret_cast<const struct inotify_event*>(ptr);
                if (ev->len > 0 && target_name == ev->name) {
                    should_reload = true;
                }
                ptr += sizeof(struct inotify_event) + ev->len;
            }
        }

        if (should_reload && !self_writing_.load()) {
            auto res = load();
            ReloadCallback cb;
            {
                std::lock_guard<std::mutex> lock(cb_mtx_);
                cb = on_reload_;
            }
            if (cb) {
                cb(res.has_value());
            }
        }
    }

    ::inotify_rm_watch(inotify_fd, watch_wd);
    ::close(inotify_fd);
}

std::expected<void, CredError> CredStore::add_user(const std::string& username,
                                                   const std::string& password,
                                                   const std::string& token) {
    if (username.empty() || username.find(':') != std::string::npos || password.empty()) {
        return std::unexpected(CredError::InvalidUser);
    }

    std::lock_guard<std::mutex> lock(mtx_);
    if (entries_.contains(username)) {
        return std::unexpected(CredError::AlreadyExists);
    }

    entries_[username] = CredEntry{username, password, token};
    return save_locked();
}

std::expected<void, CredError> CredStore::update_password(const std::string& username,
                                                          const std::string& new_password) {
    if (new_password.empty()) {
        return std::unexpected(CredError::InvalidUser);
    }

    std::lock_guard<std::mutex> lock(mtx_);
    auto it = entries_.find(username);
    if (it == entries_.end()) {
        return std::unexpected(CredError::NotFound);
    }

    it->second.password = new_password;
    return save_locked();
}

std::expected<void, CredError> CredStore::set_token(const std::string& username,
                                                    const std::string& new_token) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = entries_.find(username);
    if (it == entries_.end()) {
        return std::unexpected(CredError::NotFound);
    }

    it->second.token = new_token;
    return save_locked();
}

std::expected<void, CredError> CredStore::remove_user(const std::string& username) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (entries_.erase(username) == 0) {
        return std::unexpected(CredError::NotFound);
    }
    return save_locked();
}

std::expected<void, CredError> CredStore::verify_password(const std::string& username,
                                                          const std::string& password) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = entries_.find(username);
    if (it == entries_.end() || it->second.password != password) {
        return std::unexpected(CredError::Unauthorized);
    }
    return {};
}

std::expected<std::string, CredError> CredStore::verify_token(const std::string& token) {
    if (token.empty()) {
        return std::unexpected(CredError::Unauthorized);
    }

    std::lock_guard<std::mutex> lock(mtx_);
    for (const auto& [user, entry] : entries_) {
        if (!entry.token.empty() && entry.token == token) {
            return user;
        }
    }
    return std::unexpected(CredError::Unauthorized);
}

bool CredStore::empty() {
    std::lock_guard<std::mutex> lock(mtx_);
    return entries_.empty();
}

std::size_t CredStore::count() {
    std::lock_guard<std::mutex> lock(mtx_);
    return entries_.size();
}

std::vector<std::string> CredStore::list_users() {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<std::string> users;
    users.reserve(entries_.size());
    for (const auto& [user, _] : entries_) {
        users.push_back(user);
    }
    return users;
}

} // namespace fleet::jobs::Master
