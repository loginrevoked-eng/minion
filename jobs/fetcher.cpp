#include "fetcher.hpp"

#include <chrono>

namespace fleet::jobs::Intern {

Fetcher::Fetcher(fleet::client::TcpClient& client,
                 LocalStore& store,
                 std::string nodefp,
                 uint64_t poll_interval_ms)
    : client_(client),
      store_(store),
      nodefp_(std::move(nodefp)),
      interval_ms_(poll_interval_ms < 200 ? 200 : poll_interval_ms) {}

Fetcher::~Fetcher() {
    stop();
    join();
}

void Fetcher::set_props(std::vector<fleet::proto::KeyValue> props) {
    std::lock_guard<std::mutex> lock(props_mtx_);
    props_ = std::move(props);
}

void Fetcher::add_prop(std::string key, std::string value) {
    std::lock_guard<std::mutex> lock(props_mtx_);
    for (auto& kv : props_) {
        if (kv.key == key) {
            kv.value = std::move(value);
            return;
        }
    }
    props_.push_back(fleet::proto::KeyValue{std::move(key), std::move(value)});
}

void Fetcher::set_on_task(std::function<void(const fleet::proto::Task&)> cb) {
    std::lock_guard<std::mutex> lock(cb_mtx_);
    on_task_ = std::move(cb);
}

void Fetcher::set_on_not_eligible(std::function<void(const std::string&)> cb) {
    std::lock_guard<std::mutex> lock(cb_mtx_);
    on_not_eligible_ = std::move(cb);
}

void Fetcher::set_on_message(std::function<void(const fleet::proto::Message&)> cb) {
    std::lock_guard<std::mutex> lock(cb_mtx_);
    on_message_ = std::move(cb);
}

std::optional<fleet::proto::Task> Fetcher::take_next_task() {
    std::lock_guard<std::mutex> lock(cache_mtx_);
    if (new_tasks_.empty()) {
        return std::nullopt;
    }
    fleet::proto::Task next = std::move(new_tasks_.front());
    new_tasks_.pop_front();
    return next;
}

std::vector<fleet::proto::Task> Fetcher::take_new_tasks() {
    std::lock_guard<std::mutex> lock(cache_mtx_);
    std::vector<fleet::proto::Task> out;
    out.reserve(new_tasks_.size());
    while (!new_tasks_.empty()) {
        out.push_back(std::move(new_tasks_.front()));
        new_tasks_.pop_front();
    }
    return out;
}

std::size_t Fetcher::pending_count() {
    std::lock_guard<std::mutex> lock(cache_mtx_);
    return new_tasks_.size();
}

std::string Fetcher::last_message() {
    std::lock_guard<std::mutex> lock(cache_mtx_);
    return last_message_;
}

void Fetcher::clear_cache() {
    std::lock_guard<std::mutex> lock(cache_mtx_);
    new_tasks_.clear();
    last_message_.clear();
}

bool Fetcher::fetch_once() {
    fleet::proto::Poll req;
    req.nodefp = nodefp_;
    {
        std::lock_guard<std::mutex> lock(props_mtx_);
        req.props = props_;
    }

    auto sent = client_.send_line(fleet::proto::ProtoParser::encode(req));
    if (!sent) {
        return false;
    }

    auto line = client_.read_line();
    if (!line) {
        return false;
    }

    auto decoded = fleet::proto::ProtoParser::decode(*line);
    if (!decoded) {
        return true;
    }

    if (const auto* reply = std::get_if<fleet::proto::PollReply>(&*decoded)) {
        {
            std::lock_guard<std::mutex> lock(cache_mtx_);
            last_message_ = reply->message;
        }

        if (reply->task) {
            auto is_new = store_.record_if_new(*reply->task);
            if (is_new && *is_new) {
                {
                    std::lock_guard<std::mutex> lock(cache_mtx_);
                    new_tasks_.push_back(*reply->task);
                }

                std::function<void(const fleet::proto::Task&)> cb;
                {
                    std::lock_guard<std::mutex> lock(cb_mtx_);
                    cb = on_task_;
                }
                if (cb) {
                    cb(*reply->task);
                }
            }
        } else {
            std::function<void(const std::string&)> cb;
            {
                std::lock_guard<std::mutex> lock(cb_mtx_);
                cb = on_not_eligible_;
            }
            if (cb) {
                cb(reply->message);
            }
        }
    } else {
        std::function<void(const fleet::proto::Message&)> cb;
        {
            std::lock_guard<std::mutex> lock(cb_mtx_);
            cb = on_message_;
        }
        if (cb) {
            cb(*decoded);
        }
    }

    return true;
}

void Fetcher::start() {
    {
        std::lock_guard<std::mutex> lock(stop_mtx_);
        if (!stop_.load()) {
            return;
        }
    }

    join();

    std::lock_guard<std::mutex> lock(stop_mtx_);
    stop_.store(false);
    thread_ = std::thread([this]() {
        while (!stop_.load()) {
            if (!fetch_once()) {
                stop_.store(true);
                break;
            }

            std::unique_lock<std::mutex> lk(stop_mtx_);
            stop_cv_.wait_for(lk, std::chrono::milliseconds(interval_ms_), [this]() {
                return stop_.load();
            });
        }
    });
}

void Fetcher::stop() {
    {
        std::lock_guard<std::mutex> lock(stop_mtx_);
        if (stop_.load()) {
            return;
        }
        stop_.store(true);
    }
    stop_cv_.notify_all();
}

void Fetcher::join() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool Fetcher::stopped() {
    return stop_.load();
}

} // namespace fleet::jobs::Intern
