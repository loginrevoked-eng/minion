#include "runtime.hpp"
#include "logger.hpp"

#include <string>
#include <string_view>
#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <cctype>
#include <csignal>
#include <unistd.h>
#endif

namespace Node::Runtime
{
    const std::filesystem::path HOME_DIRECTORY = [] {
        const char* local_app_data = std::getenv("LOCALAPPDATA");
        if (!local_app_data || *local_app_data == '\0') return std::filesystem::path{};
        return std::filesystem::path(local_app_data) / "Node";
    }();

    namespace
    {
        using Log = Node::Logging::Logger;

        std::stop_source g_stop_source;

#ifdef _WIN32
        BOOL WINAPI ConsoleCtrlHandler(DWORD ctrl_type)
        {
            switch (ctrl_type)
            {
                case CTRL_C_EVENT:
                    Log::Warn("Console control event: CTRL_C_EVENT");
                    g_stop_source.request_stop();
                    return TRUE;
                case CTRL_BREAK_EVENT:
                    Log::Warn("Console control event: CTRL_BREAK_EVENT");
                    g_stop_source.request_stop();
                    return TRUE;
                case CTRL_CLOSE_EVENT:
                    Log::Warn("Console control event: CTRL_CLOSE_EVENT");
                    g_stop_source.request_stop();
                    return TRUE;
                case CTRL_LOGOFF_EVENT:
                    Log::Warn("Console control event: CTRL_LOGOFF_EVENT");
                    g_stop_source.request_stop();
                    return TRUE;
                case CTRL_SHUTDOWN_EVENT:
                    Log::Warn("Console control event: CTRL_SHUTDOWN_EVENT");
                    g_stop_source.request_stop();
                    return TRUE;
                default:
                    Log::Trace("Console control event ignored: {}", ctrl_type);
                    return FALSE;
            }
        }
#else
        void SignalHandler(int sig)
        {
            Log::Warn("Signal received: {}", sig);
            g_stop_source.request_stop();
        }
#endif
    } 

#ifdef _WIN32
    bool IsSingleInstanceWin32()
    {
        const DWORD self_pid = GetCurrentProcessId();

        wchar_t self_path[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, self_path, MAX_PATH) == 0)
        {
            Log::Error("GetModuleFileNameW failed: win32={}", GetLastError());
            return false;
        }

        const wchar_t* self_exe = wcsrchr(self_path, L'\\');
        self_exe = self_exe ? (self_exe + 1) : self_path;

        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
        {
            Log::Error("CreateToolhelp32Snapshot failed: win32={}", GetLastError());
            return false;
        }

        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);

        bool is_only = true;
        if (Process32FirstW(snap, &entry))
        {
            do
            {
                if (entry.th32ProcessID == self_pid)
                {
                    continue;
                }

                if (_wcsicmp(entry.szExeFile, self_exe) == 0)
                {
                    Log::Warn("Another instance is already running (pid={})", entry.th32ProcessID);
                    is_only = false;
                    break;
                }
            } while (Process32NextW(snap, &entry));
        }

        CloseHandle(snap);
        return is_only;
    }
#else
    bool IsSingleInstancePosix()
    {
        namespace fs = std::filesystem;
        const pid_t self_pid = ::getpid();

        std::error_code ec;
        const fs::path self_exe = fs::read_symlink("/proc/self/exe", ec);
        if (ec)
        {
            Log::Error("read_symlink(/proc/self/exe) failed: {}", ec.message());
            return false;
        }
        const std::string self_name = self_exe.filename().string();

        for (const auto& entry : fs::directory_iterator("/proc", ec))
        {
            if (!entry.is_directory(ec)) continue;

            const std::string pid_str = entry.path().filename().string();
            if (pid_str.empty() || !std::isdigit(static_cast<unsigned char>(pid_str[0]))) continue;

            pid_t pid = 0;
            try
            {
                pid = static_cast<pid_t>(std::stol(pid_str));
            }
            catch (...)
            {
                continue;
            }

            if (pid <= 0 || pid == self_pid) continue;

            const fs::path exe_link = fs::read_symlink(entry.path() / "exe", ec);
            if (ec)
            {
                ec.clear();
                continue;
            }

            if (exe_link.filename().string() == self_name)
            {
                Log::Warn("Another instance '{}' is already running (pid={})", self_name, pid);
                return false;
            }
        }

        return true;
    }
#endif

    bool IsSingleInstance()
    {
        Log::Trace("IsSingleInstance: checking running processes");
#ifdef _WIN32
        return IsSingleInstanceWin32();
#else
        return IsSingleInstancePosix();
#endif
    }

    std::stop_token RegisterSignalHandlers()
    {
        Log::Trace("RegisterSignalHandlers: installing handlers");
#ifdef _WIN32
        if (!SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE))
        {
            Log::Error("SetConsoleCtrlHandler failed: win32={}", GetLastError());
        }
        else
        {
            Log::Debug("Registered Windows console control handler");
        }
#else
        if (std::signal(SIGINT, SignalHandler) == SIG_ERR)
        {
            Log::Error("Failed to register SIGINT handler");
        }
        if (std::signal(SIGTERM, SignalHandler) == SIG_ERR)
        {
            Log::Error("Failed to register SIGTERM handler");
        }
        Log::Debug("Registered POSIX signal handlers (SIGINT, SIGTERM)");
#endif
        return g_stop_source.get_token();
    }
}
