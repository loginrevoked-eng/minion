#ifndef CLIENT_MOD_API_HPP
#define CLIENT_MOD_API_HPP

#include <cstddef>
#include <cstdint>

namespace Node
{
    namespace Settings { class KvStore; }

    struct ModApi
    {
        void* store_ptr = nullptr;
        void* cfg_ptr = nullptr;

        using StoreStringGetter = bool (__cdecl*)(void*, const char*, char*, std::size_t, std::size_t*);
        using StoreIntGetter = bool (__cdecl*)(void*, const char*, std::int64_t*);
        using StoreBoolGetter = bool (__cdecl*)(void*, const char*, bool*);
        using StoreArraySizeGetter = bool (__cdecl*)(void*, const char*, std::size_t*);
        using StoreArrayItemGetter = bool (__cdecl*)(void*, const char*, std::size_t, char*, std::size_t, std::size_t*);
        using ConfigStringGetter = bool (__cdecl*)(void*, const char*, char*, std::size_t, std::size_t*);
        using ConfigIntGetter = std::int32_t (__cdecl*)(void*, const char*, std::int32_t);
        using ConfigUInt64Getter = std::uint64_t (__cdecl*)(void*, const char*, std::uint64_t);
        using ConfigDoubleGetter = double (__cdecl*)(void*, const char*, double);
        using ConfigBoolGetter = bool (__cdecl*)(void*, const char*, bool);

        StoreStringGetter store_get_string = nullptr;
        StoreIntGetter store_get_int = nullptr;
        StoreBoolGetter store_get_bool = nullptr;
        StoreArraySizeGetter store_get_string_array_size = nullptr;
        StoreArrayItemGetter store_get_string_array_item = nullptr;
        ConfigStringGetter cfg_get_string = nullptr;
        ConfigIntGetter cfg_get_int = nullptr;
        ConfigUInt64Getter cfg_get_uint64 = nullptr;
        ConfigDoubleGetter cfg_get_double = nullptr;
        ConfigBoolGetter cfg_get_bool = nullptr;

        [[nodiscard]] Settings::KvStore* GetStore() const noexcept { return static_cast<Settings::KvStore*>(store_ptr); }
        [[nodiscard]] Settings::KvStore* GetConfig() const noexcept { return static_cast<Settings::KvStore*>(cfg_ptr); }

        [[nodiscard]] bool GetStoreString(const char* key, char* out, std::size_t capacity, std::size_t* required = nullptr) const
        { return store_get_string && store_get_string(store_ptr, key, out, capacity, required); }
        [[nodiscard]] bool GetStoreInt(const char* key, std::int64_t* out) const
        { return store_get_int && store_get_int(store_ptr, key, out); }
        [[nodiscard]] bool GetStoreBool(const char* key, bool* out) const
        { return store_get_bool && store_get_bool(store_ptr, key, out); }
        [[nodiscard]] bool GetStoreStringArraySize(const char* key, std::size_t* out) const
        { return store_get_string_array_size && store_get_string_array_size(store_ptr, key, out); }
        [[nodiscard]] bool GetStoreStringArrayItem(const char* key, std::size_t index, char* out, std::size_t capacity, std::size_t* required = nullptr) const
        { return store_get_string_array_item && store_get_string_array_item(store_ptr, key, index, out, capacity, required); }

        [[nodiscard]] bool GetConfigString(const char* key, char* out, std::size_t capacity, std::size_t* required = nullptr) const
        { return cfg_get_string && cfg_get_string(cfg_ptr, key, out, capacity, required); }
        [[nodiscard]] std::int32_t GetConfigInt(const char* key, std::int32_t fallback = 0) const
        { return cfg_get_int ? cfg_get_int(cfg_ptr, key, fallback) : fallback; }
        [[nodiscard]] std::uint64_t GetConfigUInt64(const char* key, std::uint64_t fallback = 0) const
        { return cfg_get_uint64 ? cfg_get_uint64(cfg_ptr, key, fallback) : fallback; }
        [[nodiscard]] double GetConfigDouble(const char* key, double fallback = 0.0) const
        { return cfg_get_double ? cfg_get_double(cfg_ptr, key, fallback) : fallback; }
        [[nodiscard]] bool GetConfigBool(const char* key, bool fallback = false) const
        { return cfg_get_bool ? cfg_get_bool(cfg_ptr, key, fallback) : fallback; }
    };

    [[nodiscard]] ModApi MakeModApi(Settings::KvStore* store, Settings::KvStore* cfg) noexcept;
}

#endif
