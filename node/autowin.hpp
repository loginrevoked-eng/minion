#ifndef CLIENT_AUTOWIN_HPP
#define CLIENT_AUTOWIN_HPP

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace Node::Autorun::Windows
{
    enum class InstallScope
    {
        UserWide,
        MachineWide
    };

    enum class Error
    {
        ExecutablePathFailed,
        WorkdirResolutionFailed,
        RegistryOpenFailed,
        RegistryWriteFailed,
        RegistryDeleteFailed,
        RegistryQueryFailed,
        StartupFolderLookupFailed,
        ComInitializationFailed,
        ShortcutCreationFailed,
        ShortcutRemovalFailed,
        TaskSchedulerFailed
    };

    struct RegistryOptions
    {
        std::wstring entry_name;
        std::wstring args = {};
    };

    struct ShortcutOptions
    {
        std::wstring entry_name;
        std::filesystem::path workdir = {}; 
        std::wstring args = {};
    };

    struct ScheduledTaskOptions
    {
        std::wstring task_name;
        std::filesystem::path workdir = {}; 
        std::wstring args = {};
    };

    [[nodiscard]] bool IsRunningAsAdmin() noexcept;

    
    std::expected<InstallScope, Error> AddRegistryEntryForCurrentProcess(const RegistryOptions& options);
    std::expected<void, Error> RemoveRegistryEntry(std::wstring_view entry_name);
    [[nodiscard]] std::expected<bool, Error> HasRegistryEntry(std::wstring_view entry_name);

    
    std::expected<InstallScope, Error> AddStartupFolderEntryForCurrentProcess(const ShortcutOptions& options);
    std::expected<void, Error> RemoveStartupFolderEntry(std::wstring_view entry_name);
    [[nodiscard]] std::expected<bool, Error> HasStartupFolderEntry(std::wstring_view entry_name);

    
    std::expected<InstallScope, Error> AddScheduledTaskEntryForCurrentProcess(const ScheduledTaskOptions& options);
    std::expected<void, Error> RemoveScheduledTaskEntry(std::wstring_view task_name);
    [[nodiscard]] std::expected<bool, Error> HasScheduledTaskEntry(std::wstring_view task_name);
}

#endif 
