#include "../jobs/executor.hpp"
#include "../jobs/fetcher.hpp"
#include "../jobs/store.hpp"
#include "../pp/pp.hpp"
#include "../proto/proto.hpp"
#include "tcpcl.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

static std::atomic<bool> g_quit(false);

static void on_sigint(int)
{
    g_quit.store(true);
}

static void on_sock_create(fleet::client::TcpClient& client)
{
    std::printf("[socket] Created handle=%llu\n",
                static_cast<unsigned long long>(client.sock_fd()));
}

static void on_connect(fleet::client::TcpClient&, const fleet::client::Address& addr)
{
    std::printf("[connect] Connected to %s\n", addr.to_string().c_str());
}

static void on_disconnect(fleet::client::TcpClient&, const fleet::client::Address& addr)
{
    std::printf("[disconnect] Disconnected from %s\n", addr.to_string().c_str());
}

static gcont_t get_node_name()
{
    return gcont_from_pchar((char*)"node-01");
}

static gcont_t get_tick_count()
{
    static uint64_t ticks = 0;
    return gcont_from_u64(++ticks);
}

static void on_tick(const fleet::pp::PingPong* msg, uint64_t, void* ud)
{
    auto* client = static_cast<fleet::client::TcpClient*>(ud);

    fleet::proto::PingPong ping(*msg);
    std::string payload = fleet::proto::ProtoParser::encode(ping);

    auto sent = client->send_line(payload);
    if (!sent) {
        std::fprintf(stderr, "[send err] %s\n", sent.error().str());
    } else {
        std::printf("[tick] %s (%zu bytes sent)\n", payload.c_str(), *sent);
    }
}

static void on_new_task(const fleet::proto::Task& task)
{
    std::printf("[new task] plugin=%s url=%s entry=%s args=%zu\n",
                task.plugin.c_str(),
                task.url.c_str(),
                task.entry.c_str(),
                task.args.size());
}

static void on_not_eligible(const std::string& reason)
{
    std::printf("[poll] %s\n", reason.c_str());
}

static void on_other_message(const fleet::proto::Message& msg)
{
    if (const auto* pong = std::get_if<fleet::proto::PingPong>(&msg)) {
        std::printf("[pong] ts=%llu\n",
                    static_cast<unsigned long long>(pong->inner.state.ts));
    }
}

static void merge_props(std::vector<fleet::proto::KeyValue>& dst,
                        const std::vector<fleet::proto::KeyValue>& src)
{
    for (const auto& kv : src) {
        bool updated = false;
        for (auto& existing : dst) {
            if (existing.key == kv.key) {
                existing.value = kv.value;
                updated = true;
                break;
            }
        }
        if (!updated) {
            dst.push_back(kv);
        }
    }
}

static uint64_t get_poll_interval(const std::vector<fleet::proto::KeyValue>& props,
                                  uint64_t fallback_ms)
{
    for (const auto& kv : props) {
        if (kv.key == "poll_interval_ms" && !kv.value.empty()) {
            uint64_t val = std::strtoull(kv.value.c_str(), nullptr, 10);
            if (val >= 200) {
                return val;
            }
        }
    }
    return fallback_ms;
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "Usage: %s <server_ip> [local_db_path] [max_idle_ms]\n", argv[0]);
        return 1;
    }

    std::signal(SIGINT, on_sigint);

    const char* db_path = (argc >= 3) ? argv[2] : "intern.db";
    uint64_t max_idle_ms = (argc >= 4) ? std::strtoull(argv[3], nullptr, 10) : 0;

    std::string nodefp = "node-01";
    std::vector<fleet::proto::KeyValue> node_props = {
        {"os", "windows"},
        {"arch", "x86_64"}
    };

    // 1. Open local SQLite store
    fleet::jobs::Intern::LocalStore store(db_path);
    if (auto res = store.open(); !res) {
        std::fprintf(stderr, "Store open failed: %s\n",
                     fleet::jobs::Intern::LocalStore::error_str(res.error()).c_str());
        return 1;
    }

    // 2. Configure TCP client
    fleet::client::TcpClient client({argv[1], 4389}, max_idle_ms);
    client.set_on_sock_create(on_sock_create);
    client.set_on_connect(on_connect);
    client.set_on_disconnect(on_disconnect);

    fleet::client::TcpStatus status = client.connect();
    if (!status.is_ok()) {
        std::fprintf(stderr, "Connect failed: %s\n", status.str());
        store.close();
        return 1;
    }

    // 3. Register once and persist to LocalStore, or load cached registration
    if (!store.is_registered()) {
        fleet::proto::Register reg;
        reg.nodefp = nodefp;
        reg.props = node_props;

        if (auto sent = client.send_line(fleet::proto::ProtoParser::encode(reg)); !sent) {
            std::fprintf(stderr, "Register send failed: %s\n", sent.error().str());
            client.disconnect();
            store.close();
            return 1;
        }

        auto line = client.read_line();
        if (!line) {
            std::fprintf(stderr, "Register read failed: %s\n", line.error().str());
            client.disconnect();
            store.close();
            return 1;
        }

        auto decoded = fleet::proto::ProtoParser::decode(*line);
        if (!decoded) {
            std::fprintf(stderr, "Register decode failed: %s\n",
                         fleet::proto::ProtoParser::error_str(decoded.error()).c_str());
            client.disconnect();
            store.close();
            return 1;
        }

        const auto* reply = std::get_if<fleet::proto::RegisterReply>(&*decoded);
        if (!reply) {
            std::fprintf(stderr, "Unexpected reply type during registration\n");
            client.disconnect();
            store.close();
            return 1;
        }

        // Merge server-returned props (e.g. poll_interval_ms) without losing local hardware props
        merge_props(node_props, reply->props);

        if (auto saved = store.save_registration(nodefp, node_props); !saved) {
            std::fprintf(stderr, "Save registration failed: %s\n",
                         fleet::jobs::Intern::LocalStore::error_str(saved.error()).c_str());
            client.disconnect();
            store.close();
            return 1;
        }

        std::printf("[registered] saved nodefp=%s (%zu props)\n",
                    nodefp.c_str(), node_props.size());
    } else if (auto reg_res = store.load_registration(); reg_res && *reg_res) {
        nodefp = (*reg_res)->nodefp;
        merge_props(node_props, (*reg_res)->props);
        std::printf("[registered] loaded cached nodefp=%s (%zu props)\n",
                    nodefp.c_str(), node_props.size());
    }

    // 4. Start background PingPong telemetry worker
    fleet::pp::PingPongWorker worker(on_tick, &client, 1000);
    worker.mount("node", get_node_name);
    worker.mount("ticks", get_tick_count);
    worker.start();

    // 5. Start background Intern::Fetcher using server-provided poll_interval_ms if present
    uint64_t poll_ms = get_poll_interval(node_props, 5000);
    fleet::jobs::Intern::Fetcher fetcher(client, store, nodefp, poll_ms);
    fetcher.set_props(node_props);
    fetcher.set_on_task(on_new_task);
    fetcher.set_on_not_eligible(on_not_eligible);
    fetcher.set_on_message(on_other_message);
    fetcher.start();

    // 6. Main loop: drain newly cached tasks and execute via Executor
    while (!g_quit.load()) {
        // Restart fetcher if it stopped due to a transient socket disconnect
        if (fetcher.stopped()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            if (!g_quit.load()) {
                fetcher.start();
            }
        }

        while (auto task = fetcher.take_next_task()) {
            if (auto res = fleet::jobs::Intern::Executor::execute(*task); !res) {
                std::fprintf(stderr, "[exec err] %s\n",
                             fleet::jobs::Intern::Executor::error_str(res.error()).c_str());
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    fetcher.stop();
    fetcher.join();
    worker.stop();
    worker.join();
    client.disconnect();
    store.close();
    return 0;
}
