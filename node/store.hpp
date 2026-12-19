#ifndef CLIENT_STORE_HPP
#define CLIENT_STORE_HPP

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "sqldb.hpp"

namespace Node::Settings
{
    enum class StoreError
    {
        DirectoryCreationFailed,
        FileOpenFailed,
        DatabaseOpenFailed,
        SchemaCreationFailed,
        QueryFailed,
        WriteFailed,
        ParseFailed,
        UnsupportedOperation,
        KeyNotFound,
        TypeMismatch,
        OutOfRange,
        InvalidKeyPath
    };

    struct String
    {
        std::string value;
        auto operator<=>(const String&) const = default;
    };

    struct I8
    {
        std::int8_t value = 0;
        auto operator<=>(const I8&) const = default;
    };

    struct I16
    {
        std::int16_t value = 0;
        auto operator<=>(const I16&) const = default;
    };

    struct I32
    {
        std::int32_t value = 0;
        auto operator<=>(const I32&) const = default;
    };

    struct I64
    {
        std::int64_t value = 0;
        auto operator<=>(const I64&) const = default;
    };

    struct U8
    {
        std::uint8_t value = 0;
        auto operator<=>(const U8&) const = default;
    };

    struct U16
    {
        std::uint16_t value = 0;
        auto operator<=>(const U16&) const = default;
    };

    struct U32
    {
        std::uint32_t value = 0;
        auto operator<=>(const U32&) const = default;
    };

    struct U64
    {
        std::uint64_t value = 0;
        auto operator<=>(const U64&) const = default;
    };

    struct Bool
    {
        bool value = false;
        auto operator<=>(const Bool&) const = default;
    };

    struct F64
    {
        double value = 0.0;
        auto operator<=>(const F64&) const = default;
    };

    struct ByteArray
    {
        std::vector<std::uint8_t> value;
        auto operator<=>(const ByteArray&) const = default;
    };

    struct StringArray
    {
        std::vector<std::string> value;
        auto operator<=>(const StringArray&) const = default;
    };

    struct Value
    {
        struct NullType
        {
            auto operator<=>(const NullType&) const = default;
        };

        static constexpr NullType Null{};

        using Storage = std::variant<
            NullType,
            String,
            I8,
            I16,
            I32,
            I64,
            U8,
            U16,
            U32,
            U64,
            F64,
            Bool,
            ByteArray,
            StringArray>;

        Storage data = Null;

        [[nodiscard]] bool IsNull() const noexcept
        {
            return std::holds_alternative<NullType>(data);
        }

        template <typename T>
        [[nodiscard]] bool Is() const noexcept
        {
            return std::holds_alternative<T>(data);
        }

        template <typename T>
        [[nodiscard]] const T* As() const noexcept
        {
            return std::get_if<T>(&data);
        }

        auto operator<=>(const Value&) const = default;
    };

    class IBackendJsonLoader
    {
    public:
        virtual ~IBackendJsonLoader() = default;

        [[nodiscard]] virtual std::expected<nlohmann::json, StoreError> Load() = 0;
        virtual std::expected<void, StoreError> Save(const nlohmann::json& root) const = 0;
    };

    class SqliteJsonLoader final : public IBackendJsonLoader
    {
    public:
        static std::expected<SqliteJsonLoader, StoreError> Open(const std::filesystem::path& db_path);

        [[nodiscard]] std::expected<nlohmann::json, StoreError> Load() override;
        std::expected<void, StoreError> Save(const nlohmann::json& root) const override;

        [[nodiscard]] Node::Database::Sqlite3& db() noexcept { return db_; }
        [[nodiscard]] const Node::Database::Sqlite3& db() const noexcept { return db_; }

    private:
        explicit SqliteJsonLoader(Node::Database::Sqlite3 db) noexcept;

        Node::Database::Sqlite3 db_;
    };

    class IniJsonLoader final : public IBackendJsonLoader
    {
    public:
        explicit IniJsonLoader(std::filesystem::path file_path, bool create_if_missing = true) noexcept;

        [[nodiscard]] std::expected<nlohmann::json, StoreError> Load() override;
        std::expected<void, StoreError> Save(const nlohmann::json& root) const override;

        [[nodiscard]] const std::filesystem::path& path() const noexcept { return file_path_; }

    private:
        std::filesystem::path file_path_;
        bool create_if_missing_ = true;
    };

    class CmdLineJsonLoader final : public IBackendJsonLoader
    {
    public:
        CmdLineJsonLoader(int argc, const char* const* argv);
        explicit CmdLineJsonLoader(std::span<const std::string_view> args);
        explicit CmdLineJsonLoader(std::vector<std::string> args) noexcept;

        [[nodiscard]] std::expected<nlohmann::json, StoreError> Load() override;
        std::expected<void, StoreError> Save(const nlohmann::json& root) const override;

    private:
        std::vector<std::string> args_;
    };

    class KvStore
    {
    public:
        using Error = StoreError;

        KvStore() noexcept = default;
        explicit KvStore(std::unique_ptr<IBackendJsonLoader> loader) noexcept;

        static std::expected<KvStore, Error> Create(std::unique_ptr<IBackendJsonLoader> loader);

        void SetLoader(std::unique_ptr<IBackendJsonLoader> loader) noexcept;
        [[nodiscard]] IBackendJsonLoader* Loader() noexcept { return loader_.get(); }
        [[nodiscard]] const IBackendJsonLoader* Loader() const noexcept { return loader_.get(); }

        std::expected<void, Error> SyncTo() const;
        std::expected<void, Error> SyncFrom();

        std::expected<void, Error> LoadFrom(IBackendJsonLoader& loader, bool merge = true);
        std::expected<void, Error> SaveTo(const IBackendJsonLoader& loader) const;

        [[nodiscard]] Value GetValue(std::string_view key) const;
        std::expected<void, Error> StoreValue(std::string_view key, const Value& value);

        std::expected<void, Error> SetString(std::string_view key, std::string_view value) { return StoreString(key, String{std::string(value)}); }
        std::expected<void, Error> SetInt(std::string_view key, std::int32_t value) { return StoreI32(key, I32{value}); }
        std::expected<void, Error> SetInt64(std::string_view key, std::int64_t value) { return StoreI64(key, I64{value}); }
        std::expected<void, Error> SetUInt64(std::string_view key, std::uint64_t value) { return StoreU64(key, U64{value}); }
        std::expected<void, Error> SetDouble(std::string_view key, double value) { return StoreDouble(key, F64{value}); }
        std::expected<void, Error> SetBool(std::string_view key, bool value) { return StoreBool(key, Bool{value}); }
        std::expected<void, Error> SetStringArray(std::string_view key, const std::vector<std::string>& value) { return StoreStringArray(key, StringArray{value}); }

        [[nodiscard]] std::string ReadString(std::string_view key, std::string fallback = {}) const
        { auto value = GetString(key); return value ? std::move(value->value) : std::move(fallback); }
        [[nodiscard]] std::int32_t ReadInt32(std::string_view key, std::int32_t fallback = 0) const
        { auto value = GetI32(key); return value ? value->value : fallback; }
        [[nodiscard]] std::int64_t ReadInt64(std::string_view key, std::int64_t fallback = 0) const
        { auto value = GetI64(key); return value ? value->value : fallback; }
        [[nodiscard]] std::uint64_t ReadUInt64(std::string_view key, std::uint64_t fallback = 0) const
        { auto value = GetU64(key); return value ? value->value : fallback; }
        [[nodiscard]] double ReadDouble(std::string_view key, double fallback = 0.0) const
        { auto value = GetDouble(key); return value ? value->value : fallback; }
        [[nodiscard]] bool ReadBool(std::string_view key, bool fallback = false) const
        { auto value = GetBool(key); return value ? value->value : fallback; }
        [[nodiscard]] std::vector<std::string> ReadStringArray(std::string_view key) const
        { auto value = GetStringArray(key); return value ? std::move(value->value) : std::vector<std::string>{}; }

        template <typename T>
        std::expected<void, Error> RegisterDefault(std::string_view key, T value)
        {
            if (HasKey(key)) return {};
            if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, const char*>) return SetString(key, value);
            else if constexpr (std::is_same_v<T, bool>) return SetBool(key, value);
            else if constexpr (std::is_floating_point_v<T>) return SetDouble(key, static_cast<double>(value));
            else if constexpr (std::is_unsigned_v<T>) return SetUInt64(key, static_cast<std::uint64_t>(value));
            else return SetInt64(key, static_cast<std::int64_t>(value));
        }

        std::expected<void, Error> StoreString(std::string_view key, const String& value);
        [[nodiscard]] std::expected<String, Error> GetString(std::string_view key) const;

        std::expected<void, Error> StoreI8(std::string_view key, I8 value);
        [[nodiscard]] std::expected<I8, Error> GetI8(std::string_view key) const;

        std::expected<void, Error> StoreI16(std::string_view key, I16 value);
        [[nodiscard]] std::expected<I16, Error> GetI16(std::string_view key) const;

        std::expected<void, Error> StoreI32(std::string_view key, I32 value);
        [[nodiscard]] std::expected<I32, Error> GetI32(std::string_view key) const;

        std::expected<void, Error> StoreI64(std::string_view key, I64 value);
        [[nodiscard]] std::expected<I64, Error> GetI64(std::string_view key) const;

        std::expected<void, Error> StoreU8(std::string_view key, U8 value);
        [[nodiscard]] std::expected<U8, Error> GetU8(std::string_view key) const;

        std::expected<void, Error> StoreU16(std::string_view key, U16 value);
        [[nodiscard]] std::expected<U16, Error> GetU16(std::string_view key) const;

        std::expected<void, Error> StoreU32(std::string_view key, U32 value);
        [[nodiscard]] std::expected<U32, Error> GetU32(std::string_view key) const;

        std::expected<void, Error> StoreU64(std::string_view key, U64 value);
        [[nodiscard]] std::expected<U64, Error> GetU64(std::string_view key) const;

        std::expected<void, Error> StoreBool(std::string_view key, Bool value);
        [[nodiscard]] std::expected<Bool, Error> GetBool(std::string_view key) const;
        std::expected<void, Error> StoreDouble(std::string_view key, F64 value);
        [[nodiscard]] std::expected<F64, Error> GetDouble(std::string_view key) const;

        std::expected<void, Error> StoreByteArray(std::string_view key, const ByteArray& value);
        [[nodiscard]] std::expected<ByteArray, Error> GetByteArray(std::string_view key) const;

        std::expected<void, Error> StoreStringArray(std::string_view key, const StringArray& values);
        [[nodiscard]] std::expected<StringArray, Error> GetStringArray(std::string_view key) const;

        [[nodiscard]] bool HasKey(std::string_view key) const noexcept;
        std::expected<void, Error> RemoveKey(std::string_view key);
        void Clear() noexcept;

        [[nodiscard]] const nlohmann::json& RawJson() const noexcept { return root_; }

        [[nodiscard]] Node::Database::Sqlite3& db() noexcept
        { return static_cast<SqliteJsonLoader*>(loader_.get())->db(); }
        [[nodiscard]] const Node::Database::Sqlite3& db() const noexcept
        { return static_cast<const SqliteJsonLoader*>(loader_.get())->db(); }

    private:
        std::unique_ptr<IBackendJsonLoader> loader_;
        nlohmann::json root_ = nlohmann::json::object();
    };
}

#endif
