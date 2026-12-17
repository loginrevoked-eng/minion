#include "pp.hpp"

#include <chrono>
#include <cinttypes>

namespace fleet::pp {

/* --- NodeState --- */

NodeState::NodeState()
{
    ts = 0;
}

void NodeState::setts()
{
    using namespace std::chrono;
    ts = (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool NodeState::mount(const std::string& name, stat_getter_t getter)
{
    if (name.empty() || !getter)
    {
        return false;
    }

    Stat s;
    s.name = name;
    s.value = getter();
    s.getter = getter;
    stats.push_back(s);

    return true;
}

void NodeState::collect()
{
    setts();
    for (size_t i = 0; i < stats.size(); ++i)
    {
        if (stats[i].getter)
        {
            stats[i].value = stats[i].getter();
        }
    }
}

nlohmann::json NodeState::tojson() const
{
    nlohmann::json stats_obj = nlohmann::json::object();
    for (size_t i = 0; i < stats.size(); ++i)
    {
        stats_obj[stats[i].name] = gcont_to_json(&stats[i].value);
    }

    nlohmann::json root;
    root["ts"] = ts;
    root["stats"] = stats_obj;
    return root;
}

std::string NodeState::dumpjs(const std::string& fmt) const
{
    return tojson().dump() + fmt;
}

int NodeState::fwrite(FILE *stream, const std::string& fmt) const
{
    if (!stream)
    {
        return -1;
    }

    std::string dumped = dumpjs(fmt);
    return fprintf(stream, "%s", dumped.c_str());
}

int NodeState::jwritef(FILE *out, const std::string& fmt) const
{
    return fwrite(out, fmt);
}

std::string NodeState::jwritebuf(const std::string& fmt) const
{
    return dumpjs(fmt);
}

/* --- PingPong --- */

PingPong::PingPong(MessageType kind, const NodeState& state)
{
    this->kind = kind;
    this->state = state;
}

PingPong PingPong::from_ns(MessageType kind, const NodeState& state)
{
    return PingPong(kind, state);
}

nlohmann::json PingPong::tojson() const
{
    nlohmann::json root;
    root["type"] = (kind == MSG_PING) ? "ping" : "pong";
    root["state"] = state.tojson();
    return root;
}

std::string PingPong::dumpjs(const std::string& fmt) const
{
    return tojson().dump() + fmt;
}

int PingPong::fwrite(FILE *stream, const std::string& fmt) const
{
    if (!stream)
    {
        return -1;
    }

    std::string dumped = dumpjs(fmt);
    return fprintf(stream, "%s", dumped.c_str());
}

int PingPong::jwrite(void *out, const std::string& fmt) const
{
    return fwrite((FILE *)out, fmt);
}

int PingPong::jwritef(FILE *out, const std::string& fmt) const
{
    return fwrite(out, fmt);
}

std::string PingPong::jwritebuf(const std::string& fmt) const
{
    return dumpjs(fmt);
}

/* --- PingPongWorker --- */

PingPongWorker::PingPongWorker(ping_pong_tick_cb_t cb, void* ud, uint64_t interval_ms)
{
    _on_tick = cb;
    _ud = ud;
    uint64_t min_ms = static_cast<uint64_t>(MIN_INTERVAL_MS);
    _interval_ms = (interval_ms < min_ms) ? min_ms : interval_ms;
    _stop.store(true);
}

PingPongWorker::~PingPongWorker()
{
    stop();
    join();
}

bool PingPongWorker::mount(const std::string& name, stat_getter_t getter)
{
    return _state.mount(name, getter);
}

void PingPongWorker::start()
{
    {
        std::lock_guard<std::mutex> guard(_stop_flag_mutex);
        if (!_stop.load())
        {
            return;
        }
    }

    join();

    std::lock_guard<std::mutex> guard(_stop_flag_mutex);
    _stop.store(false);
    _thread = std::thread([this]() {
        while (!_stop.load())
        {
            _state.collect();
            PingPong msg = PingPong::from_ns(MSG_PING, _state);

            if (_on_tick)
            {
                _on_tick(&msg, _interval_ms, _ud);
            }

            std::unique_lock<std::mutex> lk(_stop_flag_mutex);
            _stop_cv.wait_for(lk, std::chrono::milliseconds(_interval_ms), [this]() {
                return _stop.load();
            });
        }
    });
}

void PingPongWorker::stop()
{
    {
        std::lock_guard<std::mutex> guard(_stop_flag_mutex);
        if (_stop.load())
        {
            return;
        }
        _stop.store(true);
    }
    _stop_cv.notify_all();
}

void PingPongWorker::join()
{
    if (_thread.joinable())
    {
        _thread.join();
    }
}

bool PingPongWorker::stopped()
{
    return _stop.load();
}

} // namespace fleet::pp
