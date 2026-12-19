#ifndef CLIDGEN_HPP
#define CLIDGEN_HPP

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include "sqldb.hpp"

namespace Node::Identity
{

enum class GeneratorError
{
    Generator_Ok = 0,
    Generator_MachineIdUnavailable,
    Generator_KeygenContextFailed,
    Generator_KeygenInitFailed,
    Generator_KeygenFailed,
    Generator_KeyExtractFailed,
    Generator_DbSaveFailed,
    Generator_DbLoadFailed,
    Generator_NotFound,
    Generator_InvalidIdentity
};

struct Identity
{
    std::string machine_id;
    std::vector<uint8_t> public_key;
    std::vector<uint8_t> private_key;
};

namespace Generator
{

std::expected<void, GeneratorError> StoreClientIdentifier(const Node::Database::Sqlite3& db);
std::expected<Identity, GeneratorError> LoadClientIdentifier(const Node::Database::Sqlite3& db);
std::expected<nlohmann::json, GeneratorError> ClientIdentityJson(const Identity& identity);
}

}

#endif
