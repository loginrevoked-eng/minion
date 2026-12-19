#include "mods.hpp"

#include "logger.hpp"

namespace Node::Modules {

namespace {
using Log = Node::Logging::Logger;
} 

std::expected<Module, ModuleError> Load(const std::filesystem::path& dll_path) noexcept
{
    if (dll_path.empty())
    {
        return std::unexpected(ModuleError::InvalidPath);
    }

    Log::Trace("Modules: loading {}", dll_path.string());
    HMODULE h = ::LoadLibraryW(dll_path.c_str());
    if (!h)
    {
        Log::Error("Modules: LoadLibraryW failed for '{}' (err={})", dll_path.string(), ::GetLastError());
        return std::unexpected(ModuleError::LoadFailed);
    }

    return Module{ .handle = h };
}

std::expected<int, ModuleError> Run(const Module& mod, const Node::ModApi& api, const char* entry_name) noexcept
{
    if (!mod.is_valid())
    {
        return std::unexpected(ModuleError::InvalidHandle);
    }

    if (!entry_name || !*entry_name)
    {
        return std::unexpected(ModuleError::EntryNotFound);
    }

    auto entry = reinterpret_cast<EntryPointFn>(::GetProcAddress(mod.handle, entry_name));
    if (!entry)
    {
        Log::Error("Modules: entry point '{}' not found (err={})", entry_name, ::GetLastError());
        return std::unexpected(ModuleError::EntryNotFound);
    }

    Log::Debug("Modules: running '{}'", entry_name);
    return entry(&api);
}

void Unload(Module& mod) noexcept
{
    if (mod.is_valid())
    {
        Log::Trace("Modules: unloading module");
        ::FreeLibrary(mod.handle);
        mod.handle = nullptr;
    }
}

} 
