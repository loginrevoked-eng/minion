#pragma once

#include "gcont.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fleet::pp {

enum 
{
    MIN_INTERVAL_MS = 500
};

enum MessageType 
{
    MSG_PING,
    MSG_PONG
};

using stat_getter_t = gcont_t (*)(void);

struct Stat 
{
    std::string name;
    gcont_t value;
    stat_getter_t getter;
};

class NodeState 
{
    public:
        uint64_t ts;
        std::vector<Stat> stats;
        
        NodeState();
        bool mount(const std::string& name, stat_getter_t getter);
        void collect();

        nlohmann::json tojson() const;
        std::string dumpjs(const std::string& fmt = "") const;
        int fwrite(FILE *stream, const std::string& fmt = "") const;
        int jwrite(void *out, const std::string& fmt = "") const;
        int jwritef(FILE *out, const std::string& fmt = "") const;
        std::string jwritebuf(const std::string& fmt = "") const;

    private:
        void setts();
};

class PingPong 
{
    public:
        NodeState state;
        MessageType kind;
        PingPong(MessageType kind, const NodeState& state);
        static PingPong from_ns(MessageType kind, const NodeState& state);

        nlohmann::json tojson() const;
        std::string dumpjs(const std::string& fmt = "") const;
        int fwrite(FILE *stream, const std::string& fmt = "") const;
        int jwrite(void *out, const std::string& fmt = "") const;
        int jwritef(FILE *out, const std::string& fmt = "") const;
        std::string jwritebuf(const std::string& fmt = "") const;
};

using ping_pong_tick_cb_t = void (*)(const PingPong* msg, uint64_t tick_interval_ms, void* ud);

class PingPongWorker 
{
    public:
        ~PingPongWorker();
        PingPongWorker(ping_pong_tick_cb_t cb, void* ud, uint64_t interval_ms);
        
        bool mount(const std::string& name, stat_getter_t getter);
        void start();
        void stop();
        void join();
        bool stopped();

    private:
        std::thread _thread;
        std::mutex _stop_flag_mutex;
        std::condition_variable _stop_cv;
        uint64_t _interval_ms;
        std::atomic<bool> _stop;
        NodeState _state;
        ping_pong_tick_cb_t _on_tick;
        void* _ud;
};

} // namespace fleet::pp
