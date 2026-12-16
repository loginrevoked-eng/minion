#include "pp.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>

static std::atomic<bool> g_quit(false);

static void on_sigint(int)
{
    g_quit.store(true);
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

static void on_tick(const PingPong* msg, uint64_t tick_interval_ms, void* ud)
{
    FILE* out = (FILE*)ud;
    msg->fwrite(out, "\n");
    fflush(out);
}

int main()
{
    std::signal(SIGINT, on_sigint);

    PingPongWorker worker(on_tick, stdout, 1000);
    worker.mount("node", get_node_name);
    worker.mount("ticks", get_tick_count);
    worker.start();

    while (!g_quit.load())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    worker.stop();
    worker.join();
    return 0;
}
