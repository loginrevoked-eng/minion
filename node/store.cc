#include "store.hpp"
#include "logger.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <fstream>
#include <limits>
#include <ranges>
#include <sstream>
#include <type_traits>
#include <utility>

#include <sqlite3.h>

namespace Node::Settings
{
    namespace
    {
        using Log = Node::Logging::Logger;
        using StoredValue = std::variant<std::string, nlohmann::json::binary_t>;
        using FlattenedEntry = std::pair<std::string, StoredValue>;

        template <typename T>
        concept SignedIntWrapper =
            std::same_as<T, I8> ||
            std::same_as<T, I16> ||
            std::same_as<T, I32> ||
            std::same_as<T, I64>;

        template <typename T>
        concept UnsignedIntWrapper =
            std::same_as<T, U8> ||
            std::same_as<T, U16> ||
            std::same_as<T, U32> ||
            std::same_as<T, U64>;

        template <typename T>
        concept IntWrapper = SignedIntWrapper<T> || UnsignedIntWrapper<T>;

        class Transaction
        {
        public:
            explicit Transaction(const Node::Database::Sqlite3& db) noexcept
                : db_(db)
            {
            }

            ~Transaction()
            {
                if (active_)
                {
                    db_.Execute("ROLLBACK;");
                }
            }

            Transaction(const Transaction&) = delete;
            Transaction& operator=(const Transaction&) = delete;

            bool Begin()
            {
                active_ = db_.Execute("BEGIN IMMEDIATE TRANSACTION;").has_value();
                return active_;
            }

            bool Commit()
            {
                if (!db_.Execute("COMMIT;"))
                {
                    return false;
                }
                active_ = false;
                return true;
            }

        private:
            const Node::Database::Sqlite3& db_;
            bool active_ = false;
        };

        std::string_view Trim(std::string_view sv) noexcept
        {
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
            {
                sv.remove_prefix(1);
            }
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
            {
                sv.remove_suffix(1);
            }
            return sv;
        }

        std::expected<std::vector<std::string_view>, StoreError> SplitDotPath(std::string_view key)
        {
            Log::Trace("SplitDotPath: '{}'", key);
            if (key.empty() || key.front() == '.' || key.back() == '.')
            {
                Log::Error("SplitDotPath: invalid key path '{}'", key);
                return std::unexpected(StoreError::InvalidKeyPath);
            }

            std::vector<std::string_view> parts;
            for (auto&& part_range : key | std::views::split('.'))
            {
                std::string_view part(part_range.begin(), part_range.end());
                if (part.empty())
                {
                    Log::Error("SplitDotPath: empty segment in '{}'", key);
                    return std::unexpected(StoreError::InvalidKeyPath);
                }
                parts.push_back(part);
            }

            return parts;
        }

        const nlohmann::json* ResolveNode(const nlohmann::json& root, std::string_view key)
        {
            Log::Trace("ResolveNode: '{}'", key);
            auto parts = SplitDotPath(key);
            if (!parts)
            {
                return nullptr;
            }

            const nlohmann::json* curr = &root;
            for (std::string_view part : *parts)
            {
                if (!curr->is_object())
                {
                    Log::Trace("ResolveNode: non-object at '{}'", part);
                    return nullptr;
                }

                auto it = curr->find(std::string(part));
                if (it == curr->end())
                {
                    Log::Trace("ResolveNode: missing segment '{}'", part);
                    return nullptr;
                }
                curr = &(*it);
            }

            return curr;
        }

        std::expected<nlohmann::json*, StoreError> EnsureMutableNode(nlohmann::json& root, std::string_view key)
        {
            Log::Trace("EnsureMutableNode: '{}'", key);
            auto parts = SplitDotPath(key);
            if (!parts)
            {
                return std::unexpected(parts.error());
            }

            nlohmann::json* curr = &root;
            for (std::size_t i = 0; i < parts->size(); ++i)
            {
                if (!curr->is_object())
                {
                    Log::Trace("EnsureMutableNode: overwriting non-object at index {}", i);
                    *curr = nlohmann::json::object();
                }

                const std::string segment((*parts)[i]);
                const bool is_intermediate = (i + 1 < parts->size());
                if (is_intermediate && (!curr->contains(segment) || !(*curr)[segment].is_object()))
                {
                    Log::Trace("EnsureMutableNode: creating intermediate object '{}'", segment);
                    (*curr)[segment] = nlohmann::json::object();
                }

                curr = &(*curr)[segment];
            }

            return curr;
        }

        void FlattenJson(const nlohmann::json& node, const std::string& prefix, std::vector<FlattenedEntry>& out)
        {
            Log::Trace("FlattenJson: prefix='{}'", prefix);
            if (node.is_object())
            {
                for (const auto& [k, v] : node.items())
                {
                    FlattenJson(v, prefix.empty() ? k : (prefix + "." + k), out);
                }
                return;
            }

            if (prefix.empty() || node.is_null())
            {
                return;
            }

            if (node.is_binary())
            {
                out.emplace_back(prefix, node.get_binary());
            }
            else
            {
                out.emplace_back(prefix, node.dump());
            }
        }

        void MergeJson(nlohmann::json& target, const nlohmann::json& source)
        {
            if (!target.is_object() || !source.is_object())
            {
                target = source;
                return;
            }

            for (const auto& [k, v] : source.items())
            {
                if (v.is_object() && target.contains(k) && target[k].is_object())
                {
                    MergeJson(target[k], v);
                }
                else
                {
                    target[k] = v;
                }
            }
        }

        std::string EncodeHex(std::span<const std::uint8_t> bytes)
        {
            std::string out;
            out.reserve(bytes.size() * 2);
            for (std::uint8_t b : bytes)
            {
                out += std::format("{:02x}", b);
            }
            return out;
        }

        std::expected<std::vector<std::uint8_t>, StoreError> DecodeHex(std::string_view hex)
        {
            if (hex.size() % 2 != 0)
            {
                return std::unexpected(StoreError::ParseFailed);
            }

            std::vector<std::uint8_t> out;
            out.reserve(hex.size() / 2);
            for (std::size_t i = 0; i < hex.size(); i += 2)
            {
                std::uint8_t byte = 0;
                const auto [ptr, ec] = std::from_chars(hex.data() + i, hex.data() + i + 2, byte, 16);
                if (ec != std::errc{} || ptr != hex.data() + i + 2)
                {
                    return std::unexpected(StoreError::ParseFailed);
                }
                out.push_back(byte);
            }
            return out;
        }

        nlohmann::json ParseScalarOrJson(std::string_view raw_value)
        {
            const std::string_view trimmed = Trim(raw_value);
            if (trimmed.starts_with("hex:"))
            {
                if (auto bytes = DecodeHex(trimmed.substr(4)))
                {
                    return nlohmann::json::binary(std::move(*bytes));
                }
            }

            if (trimmed == "true")
            {
                return true;
            }
            if (trimmed == "false")
            {
                return false;
            }

            if (!trimmed.empty() &&
                (trimmed.front() == '"' || trimmed.front() == '[' || trimmed.front() == '{' ||
                 std::isdigit(static_cast<unsigned char>(trimmed.front())) || trimmed.front() == '-'))
            {
                auto parsed = nlohmann::json::parse(trimmed, nullptr, false);
                if (!parsed.is_discarded() && !parsed.is_null())
                {
                    return parsed;
                }
            }

            return std::string(trimmed);
        }

        bool BindValue(sqlite3_stmt* raw, int index, const StoredValue& value)
        {
            return std::visit(
                [raw, index](const auto& v) -> bool {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, std::string>)
                    {
                        return sqlite3_bind_text(raw, index, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT) == SQLITE_OK;
                    }
                    else
                    {
                        const void* ptr = v.empty() ? "" : static_cast<const void*>(v.data());
                        return sqlite3_bind_blob(raw, index, ptr, static_cast<int>(v.size()), SQLITE_TRANSIENT) == SQLITE_OK;
                    }
                },
                value);
        }

        Value NodeToValue(const nlohmann::json* node)
        {
            if (!node || node->is_null())
            {
                return Value{Value::Null};
            }
            if (node->is_string())
            {
                return Value{String{node->get<std::string>()}};
            }
            if (node->is_number_unsigned())
            {
                return Value{U64{node->get<std::uint64_t>()}};
            }
            if (node->is_number_integer())
            {
                return Value{I64{node->get<std::int64_t>()}};
            }
            if (node->is_number_float())
            {
                return Value{F64{node->get<double>()}};
            }
            if (node->is_boolean())
            {
                return Value{Bool{node->get<bool>()}};
            }
            if (node->is_binary())
            {
                return Value{ByteArray{static_cast<const std::vector<std::uint8_t>&>(node->get_binary())}};
            }
            if (node->is_array())
            {
                std::vector<std::string> items;
                items.reserve(node->size());
                for (const auto& item : *node)
                {
                    if (!item.is_string())
                    {
                        return Value{Value::Null};
                    }
                    items.push_back(item.get<std::string>());
                }
                return Value{StringArray{std::move(items)}};
            }
            return Value{Value::Null};
        }

        template <typename TypedWrapper>
        std::expected<TypedWrapper, StoreError> GetNonIntTyped(
            const KvStore& store,
            std::string_view key,
            std::string_view caller)
        {
            const Value val = store.GetValue(key);
            if (val.IsNull())
            {
                if (!store.HasKey(key))
                {
                    return std::unexpected(StoreError::KeyNotFound);
                }
                Log::Warn("{}: null or invalid value for key '{}'", caller, key);
                return std::unexpected(StoreError::TypeMismatch);
            }

            if (const auto* typed = val.As<TypedWrapper>())
            {
                return *typed;
            }

            Log::Warn("{}: type mismatch for key '{}'", caller, key);
            return std::unexpected(StoreError::TypeMismatch);
        }

        template <IntWrapper Wrapper>
        std::expected<Wrapper, StoreError> GetIntTyped(
            const KvStore& store,
            std::string_view key,
            std::string_view caller)
        {
            using Raw = decltype(std::declval<Wrapper>().value);

            const Value val = store.GetValue(key);
            if (val.IsNull())
            {
                if (!store.HasKey(key))
                {
                    return std::unexpected(StoreError::KeyNotFound);
                }
                Log::Warn("{}: null or invalid value for key '{}'", caller, key);
                return std::unexpected(StoreError::TypeMismatch);
            }

            if (const auto* u = val.As<U64>())
            {
                constexpr auto max_val = static_cast<std::uint64_t>(std::numeric_limits<Raw>::max());
                if (u->value > max_val)
                {
                    Log::Warn("{}: value {} out of range for key '{}'", caller, u->value, key);
                    return std::unexpected(StoreError::OutOfRange);
                }
                return Wrapper{static_cast<Raw>(u->value)};
            }

            if (const auto* s = val.As<I64>())
            {
                if constexpr (std::is_unsigned_v<Raw>)
                {
                    if (s->value < 0)
                    {
                        Log::Warn("{}: negative value {} for unsigned key '{}'", caller, s->value, key);
                        return std::unexpected(StoreError::OutOfRange);
                    }
                    const auto as_u64 = static_cast<std::uint64_t>(s->value);
                    constexpr auto max_val = static_cast<std::uint64_t>(std::numeric_limits<Raw>::max());
                    if (as_u64 > max_val)
                    {
                        Log::Warn("{}: value {} out of range for key '{}'", caller, s->value, key);
                        return std::unexpected(StoreError::OutOfRange);
                    }
                    return Wrapper{static_cast<Raw>(as_u64)};
                }
                else
                {
                    constexpr auto min_val = static_cast<std::int64_t>(std::numeric_limits<Raw>::min());
                    constexpr auto max_val = static_cast<std::int64_t>(std::numeric_limits<Raw>::max());
                    if (s->value < min_val || s->value > max_val)
                    {
                        Log::Warn("{}: value {} out of range for key '{}'", caller, s->value, key);
                        return std::unexpected(StoreError::OutOfRange);
                    }
                    return Wrapper{static_cast<Raw>(s->value)};
                }
            }

            Log::Warn("{}: type mismatch for key '{}'", caller, key);
            return std::unexpected(StoreError::TypeMismatch);
        }
    } 

    SqliteJsonLoader::SqliteJsonLoader(Node::Database::Sqlite3 db) noexcept
        : db_(std::move(db))
    {
        Log::Trace("SqliteJsonLoader: constructed");
    }

    std::expected<SqliteJsonLoader, StoreError> SqliteJsonLoader::Open(const std::filesystem::path& db_path)
    {
        Log::Trace("SqliteJsonLoader::Open: '{}'", db_path.string());
        if (const auto parent = db_path.parent_path(); !parent.empty())
        {
            std::error_code fs_ec;
            std::filesystem::create_directories(parent, fs_ec);
            if (fs_ec)
            {
                Log::Error("SqliteJsonLoader::Open: create_directories failed: {}", fs_ec.message());
                return std::unexpected(StoreError::DirectoryCreationFailed);
            }
        }

        auto db = Node::Database::Sqlite3::Open(db_path);
        if (!db)
        {
            Log::Error("SqliteJsonLoader::Open: Sqlite3::Open failed");
            return std::unexpected(StoreError::DatabaseOpenFailed);
        }

        constexpr std::string_view kSchemaSql =
            "CREATE TABLE IF NOT EXISTS kv_store ("
            "key TEXT PRIMARY KEY NOT NULL, "
            "value BLOB NOT NULL"
            ");";

        if (!db->Execute(kSchemaSql))
        {
            Log::Error("SqliteJsonLoader::Open: schema creation failed");
            return std::unexpected(StoreError::SchemaCreationFailed);
        }

        Log::Info("SqliteJsonLoader::Open: opened '{}'", db_path.string());
        return SqliteJsonLoader(std::move(*db));
    }

    std::expected<nlohmann::json, StoreError> SqliteJsonLoader::Load()
    {
        Log::Trace("SqliteJsonLoader::Load: preparing SELECT");
        auto stmt = db_.Prepare("SELECT key, value FROM kv_store;");
        if (!stmt)
        {
            Log::Error("SqliteJsonLoader::Load: prepare SELECT failed");
            return std::unexpected(StoreError::QueryFailed);
        }

        nlohmann::json loaded = nlohmann::json::object();
        sqlite3_stmt* raw = stmt->get();
        std::size_t count = 0;

        for (int rc = sqlite3_step(raw); rc != SQLITE_DONE; rc = sqlite3_step(raw))
        {
            if (rc != SQLITE_ROW)
            {
                Log::Error("SqliteJsonLoader::Load: sqlite3_step failed with rc={}", rc);
                return std::unexpected(StoreError::QueryFailed);
            }

            const auto* k_txt = reinterpret_cast<const char*>(sqlite3_column_text(raw, 0));
            const int col_type = sqlite3_column_type(raw, 1);
            if (!k_txt || col_type == SQLITE_NULL)
            {
                Log::Warn("SqliteJsonLoader::Load: skipping row with NULL key or value");
                continue;
            }

            auto node = EnsureMutableNode(loaded, k_txt);
            if (!node)
            {
                return std::unexpected(node.error());
            }

            if (col_type == SQLITE_BLOB)
            {
                const int byte_len = sqlite3_column_bytes(raw, 1);
                const auto* blob_ptr = static_cast<const std::uint8_t*>(sqlite3_column_blob(raw, 1));
                std::vector<std::uint8_t> bytes;
                if (blob_ptr && byte_len > 0)
                {
                    bytes.assign(blob_ptr, blob_ptr + byte_len);
                }
                **node = nlohmann::json::binary(std::move(bytes));
            }
            else
            {
                const auto* v_txt = reinterpret_cast<const char*>(sqlite3_column_text(raw, 1));
                if (!v_txt)
                {
                    Log::Warn("SqliteJsonLoader::Load: skipping row with unreadable text value");
                    continue;
                }
                auto parsed = nlohmann::json::parse(v_txt, nullptr, false);
                **node = parsed.is_discarded() ? nlohmann::json(v_txt) : std::move(parsed);
            }

            ++count;
        }

        Log::Debug("SqliteJsonLoader::Load: loaded {} entries", count);
        return loaded;
    }

    std::expected<void, StoreError> SqliteJsonLoader::Save(const nlohmann::json& root) const
    {
        Log::Trace("SqliteJsonLoader::Save: flattening store");
        std::vector<FlattenedEntry> entries;
        FlattenJson(root, "", entries);

        Transaction tx(db_);
        if (!tx.Begin())
        {
            Log::Error("SqliteJsonLoader::Save: BEGIN IMMEDIATE TRANSACTION failed");
            return std::unexpected(StoreError::WriteFailed);
        }

        if (!db_.Execute("DELETE FROM kv_store;"))
        {
            Log::Error("SqliteJsonLoader::Save: DELETE FROM kv_store failed");
            return std::unexpected(StoreError::WriteFailed);
        }

        auto stmt = db_.Prepare("INSERT INTO kv_store (key, value) VALUES (?, ?);");
        if (!stmt)
        {
            Log::Error("SqliteJsonLoader::Save: prepare INSERT failed");
            return std::unexpected(StoreError::WriteFailed);
        }

        sqlite3_stmt* raw = stmt->get();
        for (const auto& [k, v] : entries)
        {
            sqlite3_reset(raw);
            sqlite3_clear_bindings(raw);

            const bool ok =
                sqlite3_bind_text(raw, 1, k.data(), static_cast<int>(k.size()), SQLITE_TRANSIENT) == SQLITE_OK &&
                BindValue(raw, 2, v) &&
                sqlite3_step(raw) == SQLITE_DONE;

            if (!ok)
            {
                Log::Error("SqliteJsonLoader::Save: write failed for key '{}'", k);
                return std::unexpected(StoreError::WriteFailed);
            }
        }

        if (!tx.Commit())
        {
            Log::Error("SqliteJsonLoader::Save: COMMIT failed");
            return std::unexpected(StoreError::WriteFailed);
        }

        Log::Debug("SqliteJsonLoader::Save: committed {} entries", entries.size());
        return {};
    }

    IniJsonLoader::IniJsonLoader(std::filesystem::path file_path, bool create_if_missing) noexcept
        : file_path_(std::move(file_path))
        , create_if_missing_(create_if_missing)
    {
    }

    std::expected<nlohmann::json, StoreError> IniJsonLoader::Load()
    {
        Log::Trace("IniJsonLoader::Load: '{}'", file_path_.string());
        std::error_code fs_ec;
        if (!std::filesystem::exists(file_path_, fs_ec))
        {
            if (create_if_missing_)
            {
                return nlohmann::json::object();
            }
            Log::Error("IniJsonLoader::Load: file does not exist '{}'", file_path_.string());
            return std::unexpected(StoreError::FileOpenFailed);
        }

        std::ifstream file(file_path_);
        if (!file.is_open())
        {
            Log::Error("IniJsonLoader::Load: failed to open '{}'", file_path_.string());
            return std::unexpected(StoreError::FileOpenFailed);
        }

        nlohmann::json loaded = nlohmann::json::object();
        std::string current_section;
        std::string line;
        std::size_t line_num = 0;

        while (std::getline(file, line))
        {
            ++line_num;
            std::string_view sv = Trim(line);
            if (sv.empty() || sv.starts_with(';') || sv.starts_with('#'))
            {
                continue;
            }

            if (sv.front() == '[' && sv.back() == ']')
            {
                current_section = std::string(Trim(sv.substr(1, sv.size() - 2)));
                if (!current_section.empty() && !SplitDotPath(current_section))
                {
                    Log::Error("IniJsonLoader::Load: invalid section '{}' at line {}", current_section, line_num);
                    return std::unexpected(StoreError::InvalidKeyPath);
                }
                continue;
            }

            const std::size_t eq = sv.find('=');
            if (eq == std::string_view::npos)
            {
                Log::Error("IniJsonLoader::Load: malformed line {} in '{}'", line_num, file_path_.string());
                return std::unexpected(StoreError::ParseFailed);
            }

            const std::string_view raw_key = Trim(sv.substr(0, eq));
            const std::string_view raw_val = Trim(sv.substr(eq + 1));
            if (raw_key.empty())
            {
                Log::Error("IniJsonLoader::Load: empty key at line {}", line_num);
                return std::unexpected(StoreError::InvalidKeyPath);
            }

            const std::string full_key = current_section.empty()
                ? std::string(raw_key)
                : (current_section + "." + std::string(raw_key));

            auto node = EnsureMutableNode(loaded, full_key);
            if (!node)
            {
                return std::unexpected(node.error());
            }

            **node = ParseScalarOrJson(raw_val);
        }

        return loaded;
    }

    std::expected<void, StoreError> IniJsonLoader::Save(const nlohmann::json& root) const
    {
        Log::Trace("IniJsonLoader::Save: '{}'", file_path_.string());
        if (const auto parent = file_path_.parent_path(); !parent.empty())
        {
            std::error_code fs_ec;
            std::filesystem::create_directories(parent, fs_ec);
            if (fs_ec)
            {
                Log::Error("IniJsonLoader::Save: create_directories failed: {}", fs_ec.message());
                return std::unexpected(StoreError::DirectoryCreationFailed);
            }
        }

        std::vector<FlattenedEntry> entries;
        FlattenJson(root, "", entries);

        std::ofstream file(file_path_, std::ios::trunc);
        if (!file.is_open())
        {
            Log::Error("IniJsonLoader::Save: failed to open '{}' for writing", file_path_.string());
            return std::unexpected(StoreError::WriteFailed);
        }

        std::string active_section;
        for (const auto& [full_key, stored] : entries)
        {
            std::string section;
            std::string leaf = full_key;
            if (const std::size_t dot = full_key.rfind('.'); dot != std::string::npos)
            {
                section = full_key.substr(0, dot);
                leaf = full_key.substr(dot + 1);
            }

            if (section != active_section)
            {
                if (!active_section.empty())
                {
                    file << '\n';
                }
                active_section = section;
                if (!active_section.empty())
                {
                    file << '[' << active_section << "]\n";
                }
            }

            std::visit(
                [&file, &leaf](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, std::string>)
                    {
                        file << leaf << " = " << v << '\n';
                    }
                    else
                    {
                        file << leaf << " = hex:" << EncodeHex(v) << '\n';
                    }
                },
                stored);
        }

        if (!file.good())
        {
            Log::Error("IniJsonLoader::Save: stream error writing '{}'", file_path_.string());
            return std::unexpected(StoreError::WriteFailed);
        }

        return {};
    }

    CmdLineJsonLoader::CmdLineJsonLoader(int argc, const char* const* argv)
    {
        if (argc > 1 && argv != nullptr)
        {
            args_.reserve(static_cast<std::size_t>(argc - 1));
            for (int i = 1; i < argc; ++i)
            {
                if (argv[i] != nullptr)
                {
                    args_.emplace_back(argv[i]);
                }
            }
        }
    }

    CmdLineJsonLoader::CmdLineJsonLoader(std::span<const std::string_view> args)
    {
        args_.reserve(args.size());
        for (std::string_view arg : args)
        {
            args_.emplace_back(arg);
        }
    }

    CmdLineJsonLoader::CmdLineJsonLoader(std::vector<std::string> args) noexcept
        : args_(std::move(args))
    {
    }

    std::expected<nlohmann::json, StoreError> CmdLineJsonLoader::Load()
    {
        Log::Trace("CmdLineJsonLoader::Load: parsing {} arguments", args_.size());
        nlohmann::json loaded = nlohmann::json::object();

        for (std::size_t i = 0; i < args_.size(); ++i)
        {
            std::string_view arg = args_[i];
            if (!arg.starts_with("--") || arg.size() <= 2)
            {
                continue;
            }

            arg.remove_prefix(2);
            std::string_view key;
            nlohmann::json value;

            if (const std::size_t eq = arg.find('='); eq != std::string_view::npos)
            {
                key = arg.substr(0, eq);
                value = ParseScalarOrJson(arg.substr(eq + 1));
            }
            else
            {
                key = arg;
                if (i + 1 < args_.size() && !std::string_view(args_[i + 1]).starts_with("--"))
                {
                    value = ParseScalarOrJson(args_[++i]);
                }
                else
                {
                    value = true;
                }
            }

            auto node = EnsureMutableNode(loaded, key);
            if (!node)
            {
                return std::unexpected(node.error());
            }

            **node = std::move(value);
        }

        return loaded;
    }

    std::expected<void, StoreError> CmdLineJsonLoader::Save(const nlohmann::json&) const
    {
        Log::Warn("CmdLineJsonLoader::Save: command-line loader is read-only");
        return std::unexpected(StoreError::UnsupportedOperation);
    }

    KvStore::KvStore(std::unique_ptr<IBackendJsonLoader> loader) noexcept
        : loader_(std::move(loader))
    {
        Log::Trace("KvStore: constructed");
    }

    std::expected<KvStore, KvStore::Error> KvStore::Create(std::unique_ptr<IBackendJsonLoader> loader)
    {
        KvStore store(std::move(loader));
        if (store.loader_)
        {
            if (auto synced = store.SyncFrom(); !synced)
            {
                return std::unexpected(synced.error());
            }
        }
        return store;
    }

    void KvStore::SetLoader(std::unique_ptr<IBackendJsonLoader> loader) noexcept
    {
        loader_ = std::move(loader);
    }

    std::expected<void, KvStore::Error> KvStore::SyncTo() const
    {
        if (!loader_)
        {
            Log::Error("KvStore::SyncTo: no loader configured");
            return std::unexpected(Error::UnsupportedOperation);
        }
        return loader_->Save(root_);
    }

    std::expected<void, KvStore::Error> KvStore::SyncFrom()
    {
        if (!loader_)
        {
            Log::Error("KvStore::SyncFrom: no loader configured");
            return std::unexpected(Error::UnsupportedOperation);
        }

        auto loaded = loader_->Load();
        if (!loaded)
        {
            return std::unexpected(loaded.error());
        }

        if (!loaded->is_object())
        {
            Log::Error("KvStore::SyncFrom: loader did not return a JSON object");
            return std::unexpected(Error::ParseFailed);
        }

        root_ = std::move(*loaded);
        return {};
    }

    std::expected<void, KvStore::Error> KvStore::LoadFrom(IBackendJsonLoader& loader, bool merge)
    {
        auto loaded = loader.Load();
        if (!loaded)
        {
            return std::unexpected(loaded.error());
        }

        if (!loaded->is_object())
        {
            Log::Error("KvStore::LoadFrom: loader did not return a JSON object");
            return std::unexpected(Error::ParseFailed);
        }

        if (merge)
        {
            MergeJson(root_, *loaded);
        }
        else
        {
            root_ = std::move(*loaded);
        }

        return {};
    }

    std::expected<void, KvStore::Error> KvStore::SaveTo(const IBackendJsonLoader& loader) const
    {
        return loader.Save(root_);
    }

    Value KvStore::GetValue(std::string_view key) const
    {
        Log::Trace("KvStore::GetValue: key='{}'", key);
        return NodeToValue(ResolveNode(root_, key));
    }

    std::expected<void, KvStore::Error> KvStore::StoreValue(std::string_view key, const Value& value)
    {
        Log::Trace("KvStore::StoreValue: key='{}'", key);
        if (value.IsNull())
        {
            return RemoveKey(key);
        }

        auto node = EnsureMutableNode(root_, key);
        if (!node)
        {
            return std::unexpected(node.error());
        }

        std::visit(
            [&node](const auto& v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, Value::NullType>)
                {
                    **node = nullptr;
                }
                else if constexpr (std::is_same_v<T, ByteArray>)
                {
                    **node = nlohmann::json::binary(v.value);
                }
                else
                {
                    **node = v.value;
                }
            },
            value.data);

        return {};
    }

    std::expected<void, KvStore::Error> KvStore::StoreString(std::string_view key, const String& value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<String, KvStore::Error> KvStore::GetString(std::string_view key) const
    {
        return GetNonIntTyped<String>(*this, key, "KvStore::GetString");
    }

    std::expected<void, KvStore::Error> KvStore::StoreI8(std::string_view key, I8 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<I8, KvStore::Error> KvStore::GetI8(std::string_view key) const
    {
        return GetIntTyped<I8>(*this, key, "KvStore::GetI8");
    }

    std::expected<void, KvStore::Error> KvStore::StoreI16(std::string_view key, I16 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<I16, KvStore::Error> KvStore::GetI16(std::string_view key) const
    {
        return GetIntTyped<I16>(*this, key, "KvStore::GetI16");
    }

    std::expected<void, KvStore::Error> KvStore::StoreI32(std::string_view key, I32 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<I32, KvStore::Error> KvStore::GetI32(std::string_view key) const
    {
        return GetIntTyped<I32>(*this, key, "KvStore::GetI32");
    }

    std::expected<void, KvStore::Error> KvStore::StoreI64(std::string_view key, I64 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<I64, KvStore::Error> KvStore::GetI64(std::string_view key) const
    {
        return GetIntTyped<I64>(*this, key, "KvStore::GetI64");
    }

    std::expected<void, KvStore::Error> KvStore::StoreU8(std::string_view key, U8 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<U8, KvStore::Error> KvStore::GetU8(std::string_view key) const
    {
        return GetIntTyped<U8>(*this, key, "KvStore::GetU8");
    }

    std::expected<void, KvStore::Error> KvStore::StoreU16(std::string_view key, U16 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<U16, KvStore::Error> KvStore::GetU16(std::string_view key) const
    {
        return GetIntTyped<U16>(*this, key, "KvStore::GetU16");
    }

    std::expected<void, KvStore::Error> KvStore::StoreU32(std::string_view key, U32 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<U32, KvStore::Error> KvStore::GetU32(std::string_view key) const
    {
        return GetIntTyped<U32>(*this, key, "KvStore::GetU32");
    }

    std::expected<void, KvStore::Error> KvStore::StoreU64(std::string_view key, U64 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<U64, KvStore::Error> KvStore::GetU64(std::string_view key) const
    {
        return GetIntTyped<U64>(*this, key, "KvStore::GetU64");
    }

    std::expected<void, KvStore::Error> KvStore::StoreBool(std::string_view key, Bool value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<Bool, KvStore::Error> KvStore::GetBool(std::string_view key) const
    {
        return GetNonIntTyped<Bool>(*this, key, "KvStore::GetBool");
    }

    std::expected<void, KvStore::Error> KvStore::StoreDouble(std::string_view key, F64 value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<F64, KvStore::Error> KvStore::GetDouble(std::string_view key) const
    {
        return GetNonIntTyped<F64>(*this, key, "KvStore::GetDouble");
    }

    std::expected<void, KvStore::Error> KvStore::StoreByteArray(std::string_view key, const ByteArray& value)
    {
        return StoreValue(key, Value{value});
    }

    std::expected<ByteArray, KvStore::Error> KvStore::GetByteArray(std::string_view key) const
    {
        return GetNonIntTyped<ByteArray>(*this, key, "KvStore::GetByteArray");
    }

    std::expected<void, KvStore::Error> KvStore::StoreStringArray(std::string_view key, const StringArray& values)
    {
        return StoreValue(key, Value{values});
    }

    std::expected<StringArray, KvStore::Error> KvStore::GetStringArray(std::string_view key) const
    {
        return GetNonIntTyped<StringArray>(*this, key, "KvStore::GetStringArray");
    }

    bool KvStore::HasKey(std::string_view key) const noexcept
    {
        const nlohmann::json* node = ResolveNode(root_, key);
        return node != nullptr && !node->is_null();
    }

    std::expected<void, KvStore::Error> KvStore::RemoveKey(std::string_view key)
    {
        auto parts = SplitDotPath(key);
        if (!parts)
        {
            return std::unexpected(parts.error());
        }

        nlohmann::json* curr = &root_;
        for (std::size_t i = 0; i + 1 < parts->size(); ++i)
        {
            if (!curr->is_object())
            {
                return {};
            }

            const std::string segment((*parts)[i]);
            auto it = curr->find(segment);
            if (it == curr->end())
            {
                return {};
            }
            curr = &(*it);
        }

        if (curr->is_object())
        {
            curr->erase(std::string(parts->back()));
        }

        return {};
    }

    void KvStore::Clear() noexcept
    {
        root_ = nlohmann::json::object();
    }
}
