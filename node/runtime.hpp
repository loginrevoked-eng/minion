#ifndef CLIENT_RUNTIME_HPP
#define CLIENT_RUNTIME_HPP

#include <stop_token>
#include <filesystem>
#include <string_view>

namespace Node::Runtime
{
    extern const std::filesystem::path HOME_DIRECTORY;
    inline const std::filesystem::path& HomeDir = HOME_DIRECTORY;
    inline constexpr std::string_view SETTINGS_STORE_SQLITE_FILE = "settings.sqlite3";
    inline constexpr std::string_view STORE_SQLITE_FILE = "store.sqlite3";

#ifdef _WIN32
    bool IsSingleInstanceWin32();
#else
    bool IsSingleInstancePosix();
#endif
    bool IsSingleInstance();

    std::stop_token RegisterSignalHandlers();
}

#endif 
