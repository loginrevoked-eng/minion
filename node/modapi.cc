#include "modapi.hpp"

#include <cstring>

#include "store.hpp"

namespace Node
{
    namespace
    {
        using Settings::KvStore;

        bool CopyString(const std::string& value, char* out, std::size_t capacity, std::size_t* required)
        {
            const std::size_t bytes_needed = value.size() + 1;
            if (required) *required = bytes_needed;
            if (!out || capacity < bytes_needed) return false;
            std::memcpy(out, value.c_str(), bytes_needed);
            return true;
        }

        bool StoreString(void* ptr, const char* key, char* out, std::size_t capacity, std::size_t* required)
        {
            if (!ptr || !key) return false;
            auto value = static_cast<KvStore*>(ptr)->GetString(key);
            return value && CopyString(value->value, out, capacity, required);
        }

        bool StoreInt(void* ptr, const char* key, std::int64_t* out)
        {
            if (!ptr || !key || !out) return false;
            const auto value = static_cast<KvStore*>(ptr)->GetValue(key);
            if (const auto* v = value.As<Settings::I64>()) *out = v->value;
            else if (const auto* v = value.As<Settings::I32>()) *out = v->value;
            else if (const auto* v = value.As<Settings::U64>()) *out = static_cast<std::int64_t>(v->value);
            else if (const auto* v = value.As<Settings::U32>()) *out = v->value;
            else return false;
            return true;
        }

        bool StoreBool(void* ptr, const char* key, bool* out)
        {
            if (!ptr || !key || !out) return false;
            auto value = static_cast<KvStore*>(ptr)->GetBool(key);
            if (!value) return false;
            *out = value->value;
            return true;
        }

        bool StoreArraySize(void* ptr, const char* key, std::size_t* out)
        {
            if (!ptr || !key || !out) return false;
            auto values = static_cast<KvStore*>(ptr)->GetStringArray(key);
            if (!values) return false;
            *out = values->value.size();
            return true;
        }

        bool StoreArrayItem(void* ptr, const char* key, std::size_t index, char* out, std::size_t capacity, std::size_t* required)
        {
            if (!ptr || !key) return false;
            auto values = static_cast<KvStore*>(ptr)->GetStringArray(key);
            if (!values || index >= values->value.size()) return false;
            return CopyString(values->value[index], out, capacity, required);
        }

        bool ConfigString(void* ptr, const char* key, char* out, std::size_t capacity, std::size_t* required)
        {
            return StoreString(ptr, key, out, capacity, required);
        }

        std::int32_t ConfigInt(void* ptr, const char* key, std::int32_t fallback)
        {
            return ptr && key ? static_cast<KvStore*>(ptr)->ReadInt32(key, fallback) : fallback;
        }

        std::uint64_t ConfigUInt64(void* ptr, const char* key, std::uint64_t fallback)
        {
            return ptr && key ? static_cast<KvStore*>(ptr)->ReadUInt64(key, fallback) : fallback;
        }

        double ConfigDouble(void* ptr, const char* key, double fallback)
        {
            return ptr && key ? static_cast<KvStore*>(ptr)->ReadDouble(key, fallback) : fallback;
        }

        bool ConfigBool(void* ptr, const char* key, bool fallback)
        {
            return ptr && key ? static_cast<KvStore*>(ptr)->ReadBool(key, fallback) : fallback;
        }
    }

    ModApi MakeModApi(Settings::KvStore* store, Settings::KvStore* cfg) noexcept
    {
        return ModApi{
            .store_ptr = store,
            .cfg_ptr = cfg,
            .store_get_string = &StoreString,
            .store_get_int = &StoreInt,
            .store_get_bool = &StoreBool,
            .store_get_string_array_size = &StoreArraySize,
            .store_get_string_array_item = &StoreArrayItem,
            .cfg_get_string = &ConfigString,
            .cfg_get_int = &ConfigInt,
            .cfg_get_uint64 = &ConfigUInt64,
            .cfg_get_double = &ConfigDouble,
            .cfg_get_bool = &ConfigBool
        };
    }
}
