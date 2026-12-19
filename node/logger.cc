#include "logger.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <optional>

namespace Node::Logging {

namespace {


struct Guard {
    Guard() { Logger::EnsureLocked(); }
    ~Guard() { Logger::Unlock(); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

std::optional<Level> ParseLevel(std::string_view s) {
    std::string lower(s);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower == "trace") return Level::Trace;
    if (lower == "debug") return Level::Debug;
    if (lower == "info")  return Level::Info;
    if (lower == "warn" || lower == "warning") return Level::Warn;
    if (lower == "error") return Level::Error;
    if (lower == "fatal") return Level::Fatal;
    if (lower == "off" || lower == "none") return Level::Off;
    return std::nullopt;
}

void Dispatch(ILogCallback& cb, const LogRecord& rec) {
    switch (rec.level) {
        case Level::Trace: cb.on_trace(rec); break;
        case Level::Debug: cb.on_debug(rec); break;
        case Level::Info:  cb.on_info(rec);  break;
        case Level::Warn:  cb.on_warn(rec);  break;
        case Level::Error: cb.on_error(rec); break;
        case Level::Fatal: cb.on_fatal(rec); break;
        case Level::Off:   break;
    }
}

} 





Logger::Logger() {
#if defined(_WIN32)
    InitializeCriticalSection(&lock_);  
#else
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&lock_, &attr);
    pthread_mutexattr_destroy(&attr);
#endif
}



Logger& Logger::Instance() {
    static Logger instance;  
    return instance;
}


void Logger::EnsureLocked() {
    Logger& l = Instance();
#if defined(_WIN32)
    EnterCriticalSection(&l.lock_);
#else
    pthread_mutex_lock(&l.lock_);
#endif
}

void Logger::Unlock() {
    Logger& l = Instance();
#if defined(_WIN32)
    LeaveCriticalSection(&l.lock_);
#else
    pthread_mutex_unlock(&l.lock_);
#endif
}







void Logger::SetLevel(Level level) {
    std::atomic_ref<Level>(Instance().min_level_).store(level, std::memory_order_relaxed);
}

void Logger::SetLevel(std::string_view level_str) {
    if (auto parsed = ParseLevel(level_str)) {
        SetLevel(*parsed);
    }
    
}

void Logger::SetLogLevelString(std::string_view level_str) {
    SetLevel(level_str);
}

Level Logger::GetLevel() {
    return std::atomic_ref<Level>(Instance().min_level_).load(std::memory_order_relaxed);
}

bool Logger::ShouldLog(Level level) {
    if (level == Level::Off) return false;
    return level >= GetLevel();
}

void Logger::Disable() {
    SetLevel(Level::Off);
}





void Logger::AddCallback(std::shared_ptr<ILogCallback> callback) {
    if (!callback) return;
    Guard g;
    auto& cbs = Instance().callbacks_;
    if (std::find(cbs.begin(), cbs.end(), callback) == cbs.end()) {
        cbs.push_back(std::move(callback));
    }
}

void Logger::RemoveCallback(const std::shared_ptr<ILogCallback>& callback) {
    Guard g;
    auto& cbs = Instance().callbacks_;
    cbs.erase(std::remove(cbs.begin(), cbs.end(), callback), cbs.end());
}

void Logger::ClearCallbacks() {
    Guard g;
    Instance().callbacks_.clear();
}

void Logger::Flush() {
    Guard g;
    
    const auto snapshot = Instance().callbacks_;
    for (const auto& cb : snapshot) {
        try { cb->on_flush(); } catch (...) {}
    }
}





void Logger::Log(Level level, std::string_view message, const std::source_location& loc) {
    if (!ShouldLog(level)) return;

    const LogRecord record{
        level,
        std::string(message),
        std::chrono::system_clock::now(),
        loc.line(),
        loc.column(),
    };

    Guard g;  
    const auto snapshot = Instance().callbacks_;
    for (const auto& cb : snapshot) {
        
        try { Dispatch(*cb, record); } catch (...) {}
    }
}

void Logger::Trace(std::string_view m, const std::source_location& l) { Log(Level::Trace, m, l); }
void Logger::Debug(std::string_view m, const std::source_location& l) { Log(Level::Debug, m, l); }
void Logger::Info (std::string_view m, const std::source_location& l) { Log(Level::Info,  m, l); }
void Logger::Warn (std::string_view m, const std::source_location& l) { Log(Level::Warn,  m, l); }
void Logger::Error(std::string_view m, const std::source_location& l) { Log(Level::Error, m, l); }
void Logger::Fatal(std::string_view m, const std::source_location& l) { Log(Level::Fatal, m, l); }

} 