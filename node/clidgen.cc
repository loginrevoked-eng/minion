#include "clidgen.hpp"
#include "logger.hpp"

#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>

#include <openssl/evp.h>

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#else
    #include <unistd.h>
#endif

namespace Node::Identity::Generator
{

namespace
{

using Log = Node::Logging::Logger;

const std::string kTableName = "client_identity";

std::string BytesToHex(const std::vector<uint8_t>& bytes)
{
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (uint8_t byte : bytes) oss << std::setw(2) << static_cast<int>(byte);
    return oss.str();
}

std::expected<std::string, GeneratorError> GenerateMachineIdentifier()
{
    Log::Trace("GenerateMachineIdentifier: starting");
#ifdef _WIN32
    Log::Trace("GenerateMachineIdentifier: trying Windows Cryptography MachineGuid");
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                      "SOFTWARE\\Microsoft\\Cryptography",
                      0,
                      KEY_READ | KEY_WOW64_64KEY,
                      &hKey) == ERROR_SUCCESS)
    {
        Log::Trace("GenerateMachineIdentifier: opened Cryptography registry key");
        char buf[256];
        DWORD size = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExA(hKey, "MachineGuid", nullptr, &type,
                             reinterpret_cast<LPBYTE>(buf), &size) == ERROR_SUCCESS &&
            type == REG_SZ && size > 1)
        {
            RegCloseKey(hKey);
            Log::Debug("GenerateMachineIdentifier: read MachineGuid ({} chars)", size - 1);
            return std::string(buf, size - 1);
        }
        Log::Trace("GenerateMachineIdentifier: MachineGuid query failed or invalid type");
        RegCloseKey(hKey);
    }
    else
    {
        Log::Trace("GenerateMachineIdentifier: RegOpenKeyExA failed");
    }

    Log::Trace("GenerateMachineIdentifier: falling back to C:\\ volume serial");
    DWORD serial = 0;
    if (GetVolumeInformationA("C:\\", nullptr, 0, &serial, nullptr, nullptr, nullptr, 0))
    {
        Log::Debug("GenerateMachineIdentifier: using volume serial fallback");
        return "win-vol-" + std::to_string(serial);
    }
    Log::Error("GenerateMachineIdentifier: no Windows machine identifier available");
    return std::unexpected(GeneratorError::Generator_MachineIdUnavailable);
#else
    for (const char* path : {"/etc/machine-id", "/var/lib/dbus/machine-id"})
    {
        Log::Trace("GenerateMachineIdentifier: checking {}", path);
        std::ifstream f(path);
        std::string id;
        if (f && std::getline(f, id) && !id.empty())
        {
            Log::Debug("GenerateMachineIdentifier: read machine-id from {}", path);
            return id;
        }
    }
    Log::Error("GenerateMachineIdentifier: no POSIX machine-id available");
    return std::unexpected(GeneratorError::Generator_MachineIdUnavailable);
#endif
}

std::expected<Identity, GeneratorError> GenerateInitialKeypair()
{
    Log::Trace("GenerateInitialKeypair: allocating EVP_PKEY_CTX for Ed25519");
    using EvpCtxPtr = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
    using EvpKeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;

    EvpCtxPtr ctx(EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
    if (!ctx)
    {
        Log::Error("GenerateInitialKeypair: EVP_PKEY_CTX_new_id failed");
        return std::unexpected(GeneratorError::Generator_KeygenContextFailed);
    }

    Log::Trace("GenerateInitialKeypair: initializing keygen");
    if (EVP_PKEY_keygen_init(ctx.get()) <= 0)
    {
        Log::Error("GenerateInitialKeypair: EVP_PKEY_keygen_init failed");
        return std::unexpected(GeneratorError::Generator_KeygenInitFailed);
    }

    Log::Trace("GenerateInitialKeypair: generating Ed25519 keypair");
    EVP_PKEY* raw_pkey = nullptr;
    if (EVP_PKEY_keygen(ctx.get(), &raw_pkey) <= 0 || !raw_pkey)
    {
        Log::Error("GenerateInitialKeypair: EVP_PKEY_keygen failed");
        return std::unexpected(GeneratorError::Generator_KeygenFailed);
    }
    EvpKeyPtr pkey(raw_pkey, EVP_PKEY_free);

    Identity identity;
    size_t pub_len = 0;
    size_t priv_len = 0;
    Log::Trace("GenerateInitialKeypair: querying raw key lengths");
    if (EVP_PKEY_get_raw_public_key(pkey.get(), nullptr, &pub_len) <= 0 ||
        EVP_PKEY_get_raw_private_key(pkey.get(), nullptr, &priv_len) <= 0)
    {
        Log::Error("GenerateInitialKeypair: failed to query raw key lengths");
        return std::unexpected(GeneratorError::Generator_KeyExtractFailed);
    }

    Log::Trace("GenerateInitialKeypair: extracting pub={} bytes, priv={} bytes", pub_len, priv_len);
    identity.public_key.resize(pub_len);
    identity.private_key.resize(priv_len);
    if (EVP_PKEY_get_raw_public_key(pkey.get(), identity.public_key.data(), &pub_len) <= 0 ||
        EVP_PKEY_get_raw_private_key(pkey.get(), identity.private_key.data(), &priv_len) <= 0)
    {
        Log::Error("GenerateInitialKeypair: raw key extraction failed");
        return std::unexpected(GeneratorError::Generator_KeyExtractFailed);
    }

    Log::Debug("GenerateInitialKeypair: Ed25519 keypair generated");
    return identity;
}

}

std::expected<nlohmann::json, GeneratorError> ClientIdentityJson(const Identity& identity)
{
    if (identity.machine_id.empty() || identity.public_key.empty() || identity.private_key.empty())
        return std::unexpected(GeneratorError::Generator_InvalidIdentity);
    nlohmann::json j = nlohmann::json::object();
    j["machine_id"] = identity.machine_id;
    j["public_key"] = BytesToHex(identity.public_key);
    j["private_key"] = BytesToHex(identity.private_key);
    return j;
}

std::expected<void, GeneratorError> StoreClientIdentifier(const Node::Database::Sqlite3& db)
{
    Log::Trace("StoreClientIdentifier: checking database handle");
    if (!db.IsOpen())
    {
        Log::Error("StoreClientIdentifier: database is not open");
        return std::unexpected(GeneratorError::Generator_DbSaveFailed);
    }

    Log::Trace("StoreClientIdentifier: generating machine identifier");
    auto machine_id = GenerateMachineIdentifier();
    if (!machine_id)
    {
        Log::Error("StoreClientIdentifier: machine identifier generation failed");
        return std::unexpected(machine_id.error());
    }

    Log::Trace("StoreClientIdentifier: generating initial keypair");
    auto identity = GenerateInitialKeypair();
    if (!identity)
    {
        Log::Error("StoreClientIdentifier: keypair generation failed");
        return std::unexpected(identity.error());
    }
    identity->machine_id = std::move(*machine_id);

    const std::string create_sql =
        "CREATE TABLE IF NOT EXISTS " + kTableName + " ("
        "id INTEGER PRIMARY KEY CHECK (id = 1), "
        "machine_id TEXT NOT NULL, "
        "public_key BLOB NOT NULL, "
        "private_key BLOB NOT NULL"
        ");";

    Log::Trace("StoreClientIdentifier: ensuring table '{}' exists", kTableName);
    if (!db.Execute(create_sql))
    {
        Log::Error("StoreClientIdentifier: failed to create table '{}'", kTableName);
        return std::unexpected(GeneratorError::Generator_DbSaveFailed);
    }

    const std::string upsert_sql =
        "INSERT INTO " + kTableName + " (id, machine_id, public_key, private_key) "
        "VALUES (1, ?1, ?2, ?3) "
        "ON CONFLICT(id) DO UPDATE SET "
        "machine_id = excluded.machine_id, "
        "public_key = excluded.public_key, "
        "private_key = excluded.private_key;";

    Log::Trace("StoreClientIdentifier: preparing upsert statement");
    auto stmt = db.Prepare(upsert_sql);
    if (!stmt)
    {
        Log::Error("StoreClientIdentifier: failed to prepare upsert statement");
        return std::unexpected(GeneratorError::Generator_DbSaveFailed);
    }

    Log::Trace("StoreClientIdentifier: binding parameters (pub={}B, priv={}B)",
               identity->public_key.size(), identity->private_key.size());
    sqlite3_bind_text(stmt->get(), 1, identity->machine_id.c_str(), static_cast<int>(identity->machine_id.size()), SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt->get(), 2, identity->public_key.data(), static_cast<int>(identity->public_key.size()), SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt->get(), 3, identity->private_key.data(), static_cast<int>(identity->private_key.size()), SQLITE_TRANSIENT);

    Log::Trace("StoreClientIdentifier: executing upsert step");
    if (sqlite3_step(stmt->get()) != SQLITE_DONE)
    {
        Log::Error("StoreClientIdentifier: sqlite3_step failed");
        return std::unexpected(GeneratorError::Generator_DbSaveFailed);
    }

    Log::Info("StoreClientIdentifier: stored client identity in '{}'", kTableName);
    return {};
}

std::expected<Identity, GeneratorError> LoadClientIdentifier(const Node::Database::Sqlite3& db)
{
    Log::Trace("LoadClientIdentifier: checking database handle");
    if (!db.IsOpen())
    {
        Log::Error("LoadClientIdentifier: database is not open");
        return std::unexpected(GeneratorError::Generator_DbLoadFailed);
    }

    const std::string select_sql =
        "SELECT machine_id, public_key, private_key FROM " + kTableName + " WHERE id = 1;";

    Log::Trace("LoadClientIdentifier: preparing select statement");
    auto stmt = db.Prepare(select_sql);
    if (!stmt)
    {
        Log::Error("LoadClientIdentifier: failed to prepare select statement");
        return std::unexpected(GeneratorError::Generator_DbLoadFailed);
    }

    Log::Trace("LoadClientIdentifier: executing select step");
    int rc = sqlite3_step(stmt->get());
    if (rc == SQLITE_DONE)
    {
        Log::Debug("LoadClientIdentifier: no row found in '{}'", kTableName);
        return std::unexpected(GeneratorError::Generator_NotFound);
    }
    if (rc != SQLITE_ROW)
    {
        Log::Error("LoadClientIdentifier: sqlite3_step failed with rc={}", rc);
        return std::unexpected(GeneratorError::Generator_DbLoadFailed);
    }

    Log::Trace("LoadClientIdentifier: reading columns");
    Identity identity;

    const auto* text_ptr = reinterpret_cast<const char*>(sqlite3_column_text(stmt->get(), 0));
    int text_len = sqlite3_column_bytes(stmt->get(), 0);
    if (text_ptr && text_len > 0)
    {
        identity.machine_id.assign(text_ptr, text_len);
    }
    Log::Trace("LoadClientIdentifier: machine_id len={}", identity.machine_id.size());

    const auto* pub_ptr = static_cast<const uint8_t*>(sqlite3_column_blob(stmt->get(), 1));
    int pub_len = sqlite3_column_bytes(stmt->get(), 1);
    if (pub_ptr && pub_len > 0)
    {
        identity.public_key.assign(pub_ptr, pub_ptr + pub_len);
    }
    Log::Trace("LoadClientIdentifier: public_key len={}", identity.public_key.size());

    const auto* priv_ptr = static_cast<const uint8_t*>(sqlite3_column_blob(stmt->get(), 2));
    int priv_len = sqlite3_column_bytes(stmt->get(), 2);
    if (priv_ptr && priv_len > 0)
    {
        identity.private_key.assign(priv_ptr, priv_ptr + priv_len);
    }
    Log::Trace("LoadClientIdentifier: private_key len={}", identity.private_key.size());

    Log::Debug("LoadClientIdentifier: loaded client identity from '{}'", kTableName);
    return identity;
}

}
