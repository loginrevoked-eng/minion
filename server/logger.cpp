#include "logger.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <string>

namespace fleet::Server
{

Logger& Logger::instance()
{
    static Logger inst;
    return inst;
}

Logger::~Logger()
{
    if (file_)
    {
        std::fclose(file_);
        file_ = nullptr;
    }
}

void Logger::SetLevel(LogLevel level)
{
    auto& self = instance();
    std::lock_guard<std::mutex> lock(self.mutex_);
    self.level_ = level;
}

bool Logger::SetLevel(std::string_view level_str)
{
    std::string lower(level_str);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) 
    {
        return static_cast<char>(std::tolower(c));
    });

    LogLevel parsed;
    if (lower == "debug")
    {
        parsed = LogLevel::Debug;
    }
    else if (lower == "info")
    {
        parsed = LogLevel::Info;
    }
    else if (lower == "warn" || lower == "warning")
    {
        parsed = LogLevel::Warn;
    }
    else if (lower == "error" || lower == "err")
    {
        parsed = LogLevel::Error;
    }
    else
    {
        return false;
    }

    SetLevel(parsed);
    return true;
}

LogLevel Logger::Level()
{
    auto& self = instance();
    std::lock_guard<std::mutex> lock(self.mutex_);
    return self.level_;
}

bool Logger::SetFile(std::string_view path)
{
    auto& self = instance();
    std::lock_guard<std::mutex> lock(self.mutex_);
    if (self.file_)
    {
        std::fclose(self.file_);
        self.file_ = nullptr;
    }

    self.file_ = std::fopen(std::string(path).c_str(), "a");
    return self.file_ != nullptr;
}

void Logger::CloseFile()
{
    auto& self = instance();
    std::lock_guard<std::mutex> lock(self.mutex_);
    if (self.file_)
    {
        std::fclose(self.file_);
        self.file_ = nullptr;
    }
}

const char* Logger::level_str(LogLevel level)
{
    switch (level)
    {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

void Logger::vlog(LogLevel level, const char* fmt, va_list args)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (level < level_)
    {
        return;
    }

    auto now = std::chrono::system_clock::now();
    std::time_t now_t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_r(&now_t, &tm_buf);

    char time_str[32];
    std::strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_buf);

    std::FILE* out = (level >= LogLevel::Warn) ? stderr : stdout;

    va_list args_copy;
    if (file_)
    {
        va_copy(args_copy, args);
    }

    std::fprintf(out, "[%s] [%s] ", time_str, level_str(level));
    std::vfprintf(out, fmt, args);
    std::fputc('\n', out);
    std::fflush(out);

    if (file_)
    {
        std::fprintf(file_, "[%s] [%s] ", time_str, level_str(level));
        std::vfprintf(file_, fmt, args_copy);
        std::fputc('\n', file_);
        std::fflush(file_);
        va_end(args_copy);
    }
}

void Logger::Log(LogLevel level, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    instance().vlog(level, fmt, args);
    va_end(args);
}

void Logger::Debug(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    instance().vlog(LogLevel::Debug, fmt, args);
    va_end(args);
}

void Logger::Info(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    instance().vlog(LogLevel::Info, fmt, args);
    va_end(args);
}

void Logger::Warn(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    instance().vlog(LogLevel::Warn, fmt, args);
    va_end(args);
}

void Logger::Error(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    instance().vlog(LogLevel::Error, fmt, args);
    va_end(args);
}

}
