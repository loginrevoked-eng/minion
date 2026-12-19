#include "autowin.hpp"
#include "logger.hpp"

#include <windows.h>
#define SECURITY_WIN32
#include <security.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <taskschd.h>

#include <string>

namespace Node::Autorun::Windows
{
    namespace
    {
        using Log = Node::Logging::Logger;

        constexpr wchar_t kRunSubKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

        std::string Narrow(std::wstring_view ws)
        {
            if (ws.empty()) return {};
            int len = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()),
                                          nullptr, 0, nullptr, nullptr);
            if (len <= 0) return {};
            std::string out(static_cast<size_t>(len), '\0');
            WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()),
                                out.data(), len, nullptr, nullptr);
            return out;
        }

        const char* ScopeName(InstallScope scope) noexcept
        {
            return (scope == InstallScope::MachineWide) ? "MachineWide" : "UserWide";
        }

        struct ComScope
        {
            HRESULT hr = E_FAIL;
            bool should_uninit = false;

            ComScope()
            {
                hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                if (SUCCEEDED(hr))
                {
                    should_uninit = true;
                    Log::Trace("COM initialized (COINIT_APARTMENTTHREADED)");
                }
                else if (hr == RPC_E_CHANGED_MODE)
                {
                    hr = S_OK;
                    Log::Debug("COM already initialized with a different apartment model");
                }
                else
                {
                    Log::Error("CoInitializeEx failed: hr=0x{:08X}", static_cast<uint32_t>(hr));
                }
            }

            ~ComScope()
            {
                if (should_uninit)
                {
                    CoUninitialize();
                    Log::Trace("COM uninitialized");
                }
            }

            [[nodiscard]] bool ok() const noexcept { return SUCCEEDED(hr); }
        };

        std::expected<std::filesystem::path, Error> GetCurrentProcessPath()
        {
            std::wstring buffer(MAX_PATH, L'\0');
            while (true)
            {
                DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
                if (len == 0)
                {
                    Log::Error("GetModuleFileNameW failed: win32={}", GetLastError());
                    return std::unexpected(Error::ExecutablePathFailed);
                }
                if (len < buffer.size() - 1)
                {
                    buffer.resize(len);
                    return std::filesystem::path(buffer);
                }
                buffer.resize(buffer.size() * 2);
            }
        }

        std::expected<std::filesystem::path, Error> ResolveWorkdir(
            const std::filesystem::path& exe_path,
            const std::filesystem::path& provided_workdir)
        {
            if (provided_workdir.empty())
            {
                return exe_path.parent_path();
            }

            std::error_code ec;
            auto resolved = std::filesystem::weakly_canonical(provided_workdir, ec);
            if (ec)
            {
                Log::Error("weakly_canonical failed for workdir '{}': {}",
                           Narrow(provided_workdir.wstring()), ec.message());
                return std::unexpected(Error::WorkdirResolutionFailed);
            }
            return resolved;
        }

        std::expected<std::filesystem::path, Error> GetStartupShortcutPath(
            std::wstring_view entry_name,
            InstallScope scope)
        {
            const KNOWNFOLDERID folder_id = (scope == InstallScope::MachineWide)
                                                ? FOLDERID_CommonStartup
                                                : FOLDERID_Startup;

            PWSTR raw_path = nullptr;
            HRESULT hr = SHGetKnownFolderPath(folder_id, 0, nullptr, &raw_path);
            if (FAILED(hr))
            {
                Log::Error("SHGetKnownFolderPath failed for scope={}: hr=0x{:08X}",
                           ScopeName(scope), static_cast<uint32_t>(hr));
                return std::unexpected(Error::StartupFolderLookupFailed);
            }

            std::filesystem::path startup_dir(raw_path);
            CoTaskMemFree(raw_path);

            std::wstring filename(entry_name);
            if (!filename.ends_with(L".lnk"))
            {
                filename += L".lnk";
            }

            return startup_dir / filename;
        }
    } 

    bool IsRunningAsAdmin() noexcept
    {
        BOOL is_member = FALSE;
        SID_IDENTIFIER_AUTHORITY nt_authority = SECURITY_NT_AUTHORITY;
        PSID admin_group = nullptr;

        if (AllocateAndInitializeSid(
                &nt_authority,
                2,
                SECURITY_BUILTIN_DOMAIN_RID,
                DOMAIN_ALIAS_RID_ADMINS,
                0, 0, 0, 0, 0, 0,
                &admin_group))
        {
            CheckTokenMembership(nullptr, admin_group, &is_member);
            FreeSid(admin_group);
        }

        return is_member == TRUE;
    }

    
    
    
    std::expected<InstallScope, Error> AddRegistryEntryForCurrentProcess(const RegistryOptions& options)
    {
        auto exe_path = GetCurrentProcessPath();
        if (!exe_path)
        {
            return std::unexpected(exe_path.error());
        }

        std::wstring cmd = L"\"" + exe_path->wstring() + L"\"";
        if (!options.args.empty())
        {
            cmd += L" ";
            cmd += options.args;
        }

        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;
        const HKEY root_key = (scope == InstallScope::MachineWide) ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;

        HKEY hkey = nullptr;
        LONG status = RegOpenKeyExW(root_key, kRunSubKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hkey);
        if (status != ERROR_SUCCESS)
        {
            Log::Error("RegOpenKeyExW failed for '{}' (scope={}): status={}",
                       Narrow(options.entry_name), ScopeName(scope), status);
            return std::unexpected(Error::RegistryOpenFailed);
        }

        const auto byte_size = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        status = RegSetValueExW(
            hkey,
            options.entry_name.c_str(),
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(cmd.c_str()),
            byte_size);

        RegCloseKey(hkey);

        if (status != ERROR_SUCCESS)
        {
            Log::Error("RegSetValueExW failed for '{}' (scope={}): status={}",
                       Narrow(options.entry_name), ScopeName(scope), status);
            return std::unexpected(Error::RegistryWriteFailed);
        }

        Log::Info("Added registry autorun '{}' (scope={})", Narrow(options.entry_name), ScopeName(scope));
        return scope;
    }

    std::expected<void, Error> RemoveRegistryEntry(std::wstring_view entry_name)
    {
        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;
        const HKEY root_key = (scope == InstallScope::MachineWide) ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        const std::wstring name_str(entry_name);
        HKEY hkey = nullptr;

        LONG status = RegOpenKeyExW(root_key, kRunSubKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hkey);
        if (status != ERROR_SUCCESS)
        {
            Log::Error("RegOpenKeyExW failed on remove for '{}' (scope={}): status={}",
                       Narrow(entry_name), ScopeName(scope), status);
            return std::unexpected(Error::RegistryOpenFailed);
        }

        status = RegDeleteValueW(hkey, name_str.c_str());
        RegCloseKey(hkey);

        if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND)
        {
            Log::Error("RegDeleteValueW failed for '{}' (scope={}): status={}",
                       Narrow(entry_name), ScopeName(scope), status);
            return std::unexpected(Error::RegistryDeleteFailed);
        }

        Log::Info("Removed registry autorun '{}' (scope={})", Narrow(entry_name), ScopeName(scope));
        return {};
    }

    std::expected<bool, Error> HasRegistryEntry(std::wstring_view entry_name)
    {
        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;
        const HKEY root_key = (scope == InstallScope::MachineWide) ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        const std::wstring name_str(entry_name);
        HKEY hkey = nullptr;

        LONG status = RegOpenKeyExW(root_key, kRunSubKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &hkey);
        if (status != ERROR_SUCCESS)
        {
            Log::Error("RegOpenKeyExW failed on query for '{}' (scope={}): status={}",
                       Narrow(entry_name), ScopeName(scope), status);
            return std::unexpected(Error::RegistryOpenFailed);
        }

        DWORD type = 0;
        DWORD size = 0;
        status = RegQueryValueExW(hkey, name_str.c_str(), nullptr, &type, nullptr, &size);
        RegCloseKey(hkey);

        if (status == ERROR_FILE_NOT_FOUND)
        {
            return false;
        }
        if (status != ERROR_SUCCESS)
        {
            Log::Error("RegQueryValueExW failed for '{}' (scope={}): status={}",
                       Narrow(entry_name), ScopeName(scope), status);
            return std::unexpected(Error::RegistryQueryFailed);
        }

        return (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(wchar_t);
    }

    
    
    
    std::expected<InstallScope, Error> AddStartupFolderEntryForCurrentProcess(const ShortcutOptions& options)
    {
        auto exe_path = GetCurrentProcessPath();
        if (!exe_path)
        {
            return std::unexpected(exe_path.error());
        }

        auto workdir = ResolveWorkdir(*exe_path, options.workdir);
        if (!workdir)
        {
            return std::unexpected(workdir.error());
        }

        ComScope com;
        if (!com.ok())
        {
            return std::unexpected(Error::ComInitializationFailed);
        }

        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;

        auto lnk_path = GetStartupShortcutPath(options.entry_name, scope);
        if (!lnk_path)
        {
            return std::unexpected(lnk_path.error());
        }

        IShellLinkW* shell_link = nullptr;
        HRESULT hr = CoCreateInstance(
            CLSID_ShellLink,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_IShellLinkW,
            reinterpret_cast<void**>(&shell_link));
        if (FAILED(hr))
        {
            Log::Error("CoCreateInstance(CLSID_ShellLink) failed: hr=0x{:08X}", static_cast<uint32_t>(hr));
            return std::unexpected(Error::ShortcutCreationFailed);
        }

        shell_link->SetPath(exe_path->c_str());
        shell_link->SetWorkingDirectory(workdir->c_str());
        if (!options.args.empty())
        {
            shell_link->SetArguments(options.args.c_str());
        }

        IPersistFile* persist_file = nullptr;
        hr = shell_link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persist_file));
        if (SUCCEEDED(hr))
        {
            hr = persist_file->Save(lnk_path->c_str(), TRUE);
            persist_file->Release();
        }

        shell_link->Release();

        if (FAILED(hr))
        {
            Log::Error("Failed to save startup shortcut '{}': hr=0x{:08X}",
                       Narrow(lnk_path->wstring()), static_cast<uint32_t>(hr));
            return std::unexpected(Error::ShortcutCreationFailed);
        }

        Log::Info("Added startup shortcut '{}' (scope={})", Narrow(lnk_path->wstring()), ScopeName(scope));
        return scope;
    }

    std::expected<void, Error> RemoveStartupFolderEntry(std::wstring_view entry_name)
    {
        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;
        auto lnk_path = GetStartupShortcutPath(entry_name, scope);
        if (!lnk_path)
        {
            return std::unexpected(lnk_path.error());
        }

        std::error_code ec;
        std::filesystem::remove(*lnk_path, ec);
        if (ec)
        {
            Log::Error("Failed to remove startup shortcut '{}': {}",
                       Narrow(lnk_path->wstring()), ec.message());
            return std::unexpected(Error::ShortcutRemovalFailed);
        }

        Log::Info("Removed startup shortcut '{}'", Narrow(lnk_path->wstring()));
        return {};
    }

    std::expected<bool, Error> HasStartupFolderEntry(std::wstring_view entry_name)
    {
        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;
        auto lnk_path = GetStartupShortcutPath(entry_name, scope);
        if (!lnk_path)
        {
            return std::unexpected(lnk_path.error());
        }

        std::error_code ec;
        return std::filesystem::exists(*lnk_path, ec);
    }

}
