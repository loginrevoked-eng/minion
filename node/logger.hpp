#ifndef CLIENT_LOGGING_LOGGER_HPP
#define CLIENT_LOGGING_LOGGER_HPP

#include <chrono>
#include <concepts>
#include <cstdint>
#include <format>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#else
    #include <pthread.h>
#endif

namespace Node::Logging {

enum class Level : uint8_t {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
    Off
};

struct LogRecord {
    Level level;
    std::string message;
    std::chrono::system_clock::time_point timestamp;
    uint_least32_t line;
    uint_least32_t column;
};

class ILogCallback {
public:
    virtual ~ILogCallback() = default;

    virtual void on_trace(const LogRecord& record) {}
    virtual void on_debug(const LogRecord& record) {}
    virtual void on_info(const LogRecord& record) {}
    virtual void on_warn(const LogRecord& record) {}
    virtual void on_error(const LogRecord& record) {}
    virtual void on_fatal(const LogRecord& record) {}
    virtual void on_flush() {}
};



template <typename... Args>
struct FormatWithLocation {
    std::format_string<Args...> fmt;
    std::source_location loc;

    template <typename T>
        requires std::convertible_to<const T&, std::string_view>
    consteval FormatWithLocation(
        const T& s,
        std::source_location l = std::source_location::current())
        : fmt(s), loc(l) {}
};



template <typename... Args>
using FmtLoc = FormatWithLocation<std::type_identity_t<Args>...>;

class Logger {
public:
    static Logger& Instance();

    
    static void EnsureLocked();
    static void Unlock();

    
    static void SetLevel(Level level);
    static void SetLevel(std::string_view level_str);
    static void SetLogLevelString(std::string_view level_str);
    static Level GetLevel();
    static bool ShouldLog(Level level);
    static void Disable();

    
    static void AddCallback(std::shared_ptr<ILogCallback> callback);
    static void RemoveCallback(const std::shared_ptr<ILogCallback>& callback);
    static void ClearCallbacks();
    static void Flush();

    
    static void Log(Level level, std::string_view message,
                    const std::source_location& loc = std::source_location::current());

    static void Trace(std::string_view message,
                      const std::source_location& loc = std::source_location::current());
    static void Debug(std::string_view message,
                      const std::source_location& loc = std::source_location::current());
    static void Info(std::string_view message,
                     const std::source_location& loc = std::source_location::current());
    static void Warn(std::string_view message,
                     const std::source_location& loc = std::source_location::current());
    static void Error(std::string_view message,
                      const std::source_location& loc = std::source_location::current());
    static void Fatal(std::string_view message,
                      const std::source_location& loc = std::source_location::current());

    
    
    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Log(Level level, FmtLoc<Args...> fmt_loc, Args&&... args) {
        if (!ShouldLog(level)) return;
        
        
        std::string msg = std::vformat(fmt_loc.fmt.get(), std::make_format_args(args...));

        
        
        
        using PlainLog = void (*)(Level, std::string_view, const std::source_location&);
        static_cast<PlainLog>(&Logger::Log)(level, msg, fmt_loc.loc);
    }

    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Trace(FmtLoc<Args...> fmt_loc, Args&&... args) {
        Log(Level::Trace, fmt_loc, std::forward<Args>(args)...);
    }

    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Debug(FmtLoc<Args...> fmt_loc, Args&&... args) {
        Log(Level::Debug, fmt_loc, std::forward<Args>(args)...);
    }

    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Info(FmtLoc<Args...> fmt_loc, Args&&... args) {
        Log(Level::Info, fmt_loc, std::forward<Args>(args)...);
    }

    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Warn(FmtLoc<Args...> fmt_loc, Args&&... args) {
        Log(Level::Warn, fmt_loc, std::forward<Args>(args)...);
    }

    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Error(FmtLoc<Args...> fmt_loc, Args&&... args) {
        Log(Level::Error, fmt_loc, std::forward<Args>(args)...);
    }

    template <typename... Args>
        requires (sizeof...(Args) > 0)
    static void Fatal(FmtLoc<Args...> fmt_loc, Args&&... args) {
        Log(Level::Fatal, fmt_loc, std::forward<Args>(args)...);
    }
private:
    Logger();
    ~Logger() {
        for (auto& cb : callbacks_) {
            if (cb) {
                cb->on_flush();
            }
        }
        callbacks_.clear();
#if defined(_WIN32)
        DeleteCriticalSection(&lock_);
#else
        pthread_mutex_destroy(&lock_);
#endif
    }

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    Level min_level_{Level::Info};
    std::vector<std::shared_ptr<ILogCallback>> callbacks_;

#if defined(_WIN32)
    CRITICAL_SECTION lock_;
#else
    pthread_mutex_t lock_;
#endif
};

} 

#endif 