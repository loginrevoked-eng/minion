#include "../pp/pp.hpp"
#include "tcpcl.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <thread>

static std::atomic<bool> g_quit(false);

static void on_sigint(int)
{
    g_quit.store(true);
}

static void on_sock_create(TcpClient& client)
{
    std::printf("[socket] Created handle=%llu\n",
                static_cast<unsigned long long>(client.sock_fd()));
}

static void on_connect(TcpClient&, const Address& addr)
{
    std::printf("[connect] Connected to %s\n", addr.to_string().c_str());
}

static void on_disconnect(TcpClient&, const Address& addr)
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

static void on_tick(const PingPong* msg, uint64_t, void* ud)
{
    TcpClient* client = static_cast<TcpClient*>(ud);

    std::string payload = msg->jwritebuf();
    auto sent = client->send_line(payload);
    if (!sent) {
        std::fprintf(stderr, "[send err] %s\n", sent.error().str());
        g_quit.store(true);
    } else {
        std::printf("[tick] %s (%zu bytes sent)\n", payload.c_str(), *sent);
    }
}

int main(int argc, char **argv)
{
    std::signal(SIGINT, on_sigint);

    TcpClient client({argv[1], argv[2]});
    client.set_on_sock_create(on_sock_create);
    client.set_on_connect(on_connect);
    client.set_on_disconnect(on_disconnect);

    TcpStatus status = client.connect();
    if (!status.is_ok()) {
        std::fprintf(stderr, "Connect failed: %s\n", status.str());
        return 1;
    }

    PingPongWorker worker(on_tick, &client, 1000);
    worker.mount("node", get_node_name);
    worker.mount("ticks", get_tick_count);
    worker.start();

    while (!g_quit.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    worker.stop();
    worker.join();
    client.disconnect();
    return 0;
}
