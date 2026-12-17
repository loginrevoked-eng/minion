#ifndef FETCHER_HPP
#define FETCHER_HPP

#include "../client/tcpcl.hpp"
#include "../proto/proto.hpp"
#include "store.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace fleet::jobs::Intern {

class Fetcher {
public:
    Fetcher(fleet::client::TcpClient& client,
            LocalStore& store,
            std::string nodefp,
            uint64_t poll_interval_ms = 5000);
    ~Fetcher();

    void set_props(std::vector<fleet::proto::KeyValue> props);
    void add_prop(std::string key, std::string value);

    void set_on_task(std::function<void(const fleet::proto::Task&)> cb);
    void set_on_not_eligible(std::function<void(const std::string&)> cb);
    void set_on_message(std::function<void(const fleet::proto::Message&)> cb);

    void start();
    void stop();
    void join();
    bool stopped();

    bool fetch_once();

    // Thread-safe access to newly discovered tasks kept in memory
    std::optional<fleet::proto::Task> take_next_task();
    std::vector<fleet::proto::Task> take_new_tasks();
    std::size_t pending_count();
    std::string last_message();
    void clear_cache();

private:
    fleet::client::TcpClient& client_;
    LocalStore& store_;
    std::string nodefp_;
    uint64_t interval_ms_;

    std::mutex props_mtx_;
    std::vector<fleet::proto::KeyValue> props_;

    std::mutex cache_mtx_;
    std::deque<fleet::proto::Task> new_tasks_;
    std::string last_message_;

    std::mutex cb_mtx_;
    std::function<void(const fleet::proto::Task&)> on_task_;
    std::function<void(const std::string&)> on_not_eligible_;
    std::function<void(const fleet::proto::Message&)> on_message_;

    std::thread thread_;
    std::mutex stop_mtx_;
    std::condition_variable stop_cv_;
    std::atomic<bool> stop_{true};
};

} // namespace fleet::jobs::Intern

#endif // FETCHER_HPP
