#pragma once

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string_view>

namespace fleet::Server
{

enum class LogLevel
{
    Debug = 0,
    Info,
    Warn,
    Error
};

class Logger
{
public:
    static Logger& instance();

    static void SetLevel(LogLevel level);
    static bool SetLevel(std::string_view level_str);
    static LogLevel Level();

    static bool SetFile(std::string_view path);
    static void CloseFile();

    static void Log(LogLevel level, const char* fmt, ...);

    static void Debug(const char* fmt, ...);
    static void Info(const char* fmt, ...);
    static void Warn(const char* fmt, ...);
    static void Error(const char* fmt, ...);

private:
    Logger() = default;
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void vlog(LogLevel level, const char* fmt, va_list args);
    static const char* level_str(LogLevel level);

    mutable std::mutex mutex_;
    LogLevel level_ = LogLevel::Info;
    std::FILE* file_ = nullptr;
};

}
