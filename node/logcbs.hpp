#ifndef CLIENT_LOGGING_LOGCBS_HPP
#define CLIENT_LOGGING_LOGCBS_HPP

#include "logger.hpp"

#include <cstdio>
#include <string>
#include <string_view>

namespace Node::Logging {


class LogConsoleCallback : public ILogCallback {
public:
    LogConsoleCallback() = default;
    ~LogConsoleCallback() override = default;

    void on_trace(const LogRecord& record) override;
    void on_debug(const LogRecord& record) override;
    void on_info(const LogRecord& record) override;
    void on_warn(const LogRecord& record) override;
    void on_error(const LogRecord& record) override;
    void on_fatal(const LogRecord& record) override;
    void on_flush() override;

private:
    void Write(std::FILE* stream, std::string_view level_tag, const LogRecord& record);
};


class LogFileCallback : public ILogCallback {
public:
    explicit LogFileCallback(const std::string& file_path, bool append = true);
    ~LogFileCallback() override;

    LogFileCallback(const LogFileCallback&) = delete;
    LogFileCallback& operator=(const LogFileCallback&) = delete;

    bool IsOpen() const;

    void on_trace(const LogRecord& record) override;
    void on_debug(const LogRecord& record) override;
    void on_info(const LogRecord& record) override;
    void on_warn(const LogRecord& record) override;
    void on_error(const LogRecord& record) override;
    void on_fatal(const LogRecord& record) override;
    void on_flush() override;

private:
    void Write(std::string_view level_tag, const LogRecord& record);

    std::string path_;
    std::FILE* file_{nullptr};
};


class LogJsonCallback : public ILogCallback {
public:
    explicit LogJsonCallback(const std::string& file_path, bool append = true);
    ~LogJsonCallback() override;

    LogJsonCallback(const LogJsonCallback&) = delete;
    LogJsonCallback& operator=(const LogJsonCallback&) = delete;

    bool IsOpen() const;

    void on_trace(const LogRecord& record) override;
    void on_debug(const LogRecord& record) override;
    void on_info(const LogRecord& record) override;
    void on_warn(const LogRecord& record) override;
    void on_error(const LogRecord& record) override;
    void on_fatal(const LogRecord& record) override;
    void on_flush() override;

private:
    void Write(std::string_view level_tag, const LogRecord& record);

    std::string path_;
    std::FILE* file_{nullptr};
};

} 

#endif 
