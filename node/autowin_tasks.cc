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
    std::expected<InstallScope, Error> AddScheduledTaskEntryForCurrentProcess(const ScheduledTaskOptions& options)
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

        ITaskService* service = nullptr;
        HRESULT hr = CoCreateInstance(
            CLSID_TaskScheduler,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_ITaskService,
            reinterpret_cast<void**>(&service));
        if (FAILED(hr))
        {
            Log::Error("CoCreateInstance(CLSID_TaskScheduler) failed: hr=0x{:08X}", static_cast<uint32_t>(hr));
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        VARIANT empty_var;
        VariantInit(&empty_var);

        hr = service->Connect(empty_var, empty_var, empty_var, empty_var);
        if (FAILED(hr))
        {
            Log::Error("ITaskService::Connect failed: hr=0x{:08X}", static_cast<uint32_t>(hr));
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        ITaskFolder* root_folder = nullptr;
        BSTR root_path = SysAllocString(L"\\");
        hr = service->GetFolder(root_path, &root_folder);
        SysFreeString(root_path);
        if (FAILED(hr))
        {
            Log::Error("ITaskService::GetFolder(\\\\) failed: hr=0x{:08X}", static_cast<uint32_t>(hr));
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        ITaskDefinition* task_def = nullptr;
        hr = service->NewTask(0, &task_def);
        if (FAILED(hr))
        {
            Log::Error("ITaskService::NewTask failed: hr=0x{:08X}", static_cast<uint32_t>(hr));
            root_folder->Release();
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        const InstallScope scope = IsRunningAsAdmin() ? InstallScope::MachineWide : InstallScope::UserWide;
        const bool is_machine = (scope == InstallScope::MachineWide);

        IPrincipal* principal = nullptr;
        if (SUCCEEDED(task_def->get_Principal(&principal)))
        {
            if (is_machine)
            {
                BSTR sys_user = SysAllocString(L"NT AUTHORITY\\SYSTEM");
                principal->put_UserId(sys_user);
                principal->put_LogonType(TASK_LOGON_SERVICE_ACCOUNT);
                principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
                SysFreeString(sys_user);
            }
            else
            {
                wchar_t user_buf[256] = {};
                ULONG user_len = 256;
                if (GetUserNameExW(NameSamCompatible, user_buf, &user_len))
                {
                    BSTR cur_user = SysAllocString(user_buf);
                    principal->put_UserId(cur_user);
                    SysFreeString(cur_user);
                }
                principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
                principal->put_RunLevel(TASK_RUNLEVEL_LUA);
            }
            principal->Release();
        }

        ITaskSettings* settings = nullptr;
        if (SUCCEEDED(task_def->get_Settings(&settings)))
        {
            settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
            settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
            BSTR exec_limit = SysAllocString(L"PT0S");
            settings->put_ExecutionTimeLimit(exec_limit);
            SysFreeString(exec_limit);
            settings->Release();
        }

        ITriggerCollection* triggers = nullptr;
        if (SUCCEEDED(task_def->get_Triggers(&triggers)))
        {
            ITrigger* trigger = nullptr;
            const TASK_TRIGGER_TYPE2 trigger_type = is_machine ? TASK_TRIGGER_BOOT : TASK_TRIGGER_LOGON;
            if (SUCCEEDED(triggers->Create(trigger_type, &trigger)))
            {
                trigger->Release();
            }
            triggers->Release();
        }

        IActionCollection* actions = nullptr;
        if (SUCCEEDED(task_def->get_Actions(&actions)))
        {
            IAction* action = nullptr;
            if (SUCCEEDED(actions->Create(TASK_ACTION_EXEC, &action)))
            {
                IExecAction* exec_action = nullptr;
                if (SUCCEEDED(action->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec_action))))
                {
                    BSTR bstr_exe = SysAllocString(exe_path->c_str());
                    BSTR bstr_dir = SysAllocString(workdir->c_str());
                    exec_action->put_Path(bstr_exe);
                    exec_action->put_WorkingDirectory(bstr_dir);
                    SysFreeString(bstr_exe);
                    SysFreeString(bstr_dir);

                    if (!options.args.empty())
                    {
                        BSTR bstr_args = SysAllocString(options.args.c_str());
                        exec_action->put_Arguments(bstr_args);
                        SysFreeString(bstr_args);
                    }
                    exec_action->Release();
                }
                action->Release();
            }
            actions->Release();
        }

        BSTR bstr_task_name = SysAllocString(options.task_name.c_str());
        IRegisteredTask* registered_task = nullptr;

        const TASK_LOGON_TYPE logon_type = is_machine ? TASK_LOGON_SERVICE_ACCOUNT : TASK_LOGON_INTERACTIVE_TOKEN;

        hr = root_folder->RegisterTaskDefinition(
            bstr_task_name,
            task_def,
            TASK_CREATE_OR_UPDATE,
            empty_var,
            empty_var,
            logon_type,
            empty_var,
            &registered_task);

        SysFreeString(bstr_task_name);
        if (registered_task)
        {
            registered_task->Release();
        }
        task_def->Release();
        root_folder->Release();
        service->Release();

        if (FAILED(hr))
        {
            Log::Error("RegisterTaskDefinition failed for '{}' (scope={}): hr=0x{:08X}",
                       Narrow(options.task_name), ScopeName(scope), static_cast<uint32_t>(hr));
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        Log::Info("Registered scheduled task '{}' (scope={})", Narrow(options.task_name), ScopeName(scope));
        return scope;
    }

    std::expected<void, Error> RemoveScheduledTaskEntry(std::wstring_view task_name)
    {
        ComScope com;
        if (!com.ok())
        {
            return std::unexpected(Error::ComInitializationFailed);
        }

        ITaskService* service = nullptr;
        HRESULT hr = CoCreateInstance(
            CLSID_TaskScheduler,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_ITaskService,
            reinterpret_cast<void**>(&service));
        if (FAILED(hr))
        {
            Log::Error("CoCreateInstance(CLSID_TaskScheduler) failed on remove: hr=0x{:08X}",
                       static_cast<uint32_t>(hr));
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        VARIANT empty_var;
        VariantInit(&empty_var);

        if (FAILED(service->Connect(empty_var, empty_var, empty_var, empty_var)))
        {
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        ITaskFolder* root_folder = nullptr;
        BSTR root_path = SysAllocString(L"\\");
        hr = service->GetFolder(root_path, &root_folder);
        SysFreeString(root_path);
        if (FAILED(hr))
        {
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        const std::wstring name_str(task_name);
        BSTR bstr_task_name = SysAllocString(name_str.c_str());
        hr = root_folder->DeleteTask(bstr_task_name, 0);
        SysFreeString(bstr_task_name);

        root_folder->Release();
        service->Release();

        if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        {
            Log::Error("DeleteTask failed for '{}': hr=0x{:08X}", Narrow(task_name), static_cast<uint32_t>(hr));
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        Log::Info("Removed scheduled task '{}'", Narrow(task_name));
        return {};
    }

    std::expected<bool, Error> HasScheduledTaskEntry(std::wstring_view task_name)
    {
        ComScope com;
        if (!com.ok())
        {
            return std::unexpected(Error::ComInitializationFailed);
        }

        ITaskService* service = nullptr;
        HRESULT hr = CoCreateInstance(
            CLSID_TaskScheduler,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_ITaskService,
            reinterpret_cast<void**>(&service));
        if (FAILED(hr))
        {
            Log::Error("CoCreateInstance(CLSID_TaskScheduler) failed on query: hr=0x{:08X}",
                       static_cast<uint32_t>(hr));
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        VARIANT empty_var;
        VariantInit(&empty_var);

        if (FAILED(service->Connect(empty_var, empty_var, empty_var, empty_var)))
        {
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        ITaskFolder* root_folder = nullptr;
        BSTR root_path = SysAllocString(L"\\");
        hr = service->GetFolder(root_path, &root_folder);
        SysFreeString(root_path);
        if (FAILED(hr))
        {
            service->Release();
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        const std::wstring name_str(task_name);
        BSTR bstr_task_name = SysAllocString(name_str.c_str());
        IRegisteredTask* task = nullptr;
        hr = root_folder->GetTask(bstr_task_name, &task);
        SysFreeString(bstr_task_name);

        if (task)
        {
            task->Release();
        }
        root_folder->Release();
        service->Release();

        if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        {
            return false;
        }
        if (FAILED(hr))
        {
            Log::Error("GetTask failed for '{}': hr=0x{:08X}", Narrow(task_name), static_cast<uint32_t>(hr));
            return std::unexpected(Error::TaskSchedulerFailed);
        }

        return true;
    }
}
