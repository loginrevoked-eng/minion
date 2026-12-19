#ifndef CLIENT_MODS_HPP
#define CLIENT_MODS_HPP

#include <windows.h>

#include <expected>
#include <filesystem>

#include "modapi.hpp"

namespace Node::Modules {

enum class ModuleError
{
    InvalidPath,
    LoadFailed,
    InvalidHandle,
    EntryNotFound
};

struct Module
{
    HMODULE handle = nullptr;
    bool is_valid() const noexcept { return handle != nullptr; }
};

using EntryPointFn = int(__cdecl*)(const Node::ModApi*);

std::expected<Module, ModuleError> Load(const std::filesystem::path& dll_path) noexcept;
std::expected<int, ModuleError> Run(const Module& mod, const Node::ModApi& api, const char* entry_name = "module_main") noexcept;
void Unload(Module& mod) noexcept;

} 

#endif 
