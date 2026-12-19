#include "sqldb.hpp"
#include "logger.hpp"

namespace Node::Database
{

namespace
{
using Log = Node::Logging::Logger;
} 

Sqlite3::Sqlite3(DbPtr db) noexcept
    : db_(std::move(db))
{
    Log::Trace("Sqlite3: constructed (open={})", db_ != nullptr);
}

std::expected<Sqlite3, SqlError> Sqlite3::Open(const std::filesystem::path& db_path)
{
    Log::Trace("Sqlite3::Open: opening '{}'", db_path.string());
    sqlite3* raw_db = nullptr;
    if (sqlite3_open(db_path.string().c_str(), &raw_db) != SQLITE_OK)
    {
        Log::Trace("Sqlite3::Open: sqlite3_open failed");
        if (raw_db)
        {
            Log::Trace("Sqlite3::Open: closing partial handle");
            sqlite3_close(raw_db);
        }
        return std::unexpected(SqlError::Sql_OpenFailed);
    }
    Log::Trace("Sqlite3::Open: opened '{}'", db_path.string());
    return Sqlite3(DbPtr(raw_db, sqlite3_close));
}

bool Sqlite3::IsOpen() const noexcept
{
    Log::Trace("Sqlite3::IsOpen: {}", db_ != nullptr);
    return db_ != nullptr;
}

sqlite3* Sqlite3::Raw() const noexcept
{
    Log::Trace("Sqlite3::Raw: {}", static_cast<const void*>(db_.get()));
    return db_.get();
}

std::expected<void, SqlError> Sqlite3::Execute(std::string_view sql) const
{
    Log::Trace("Sqlite3::Execute: {} bytes", sql.size());
    if (!db_)
    {
        Log::Trace("Sqlite3::Execute: db closed");
        return std::unexpected(SqlError::Sql_Closed);
    }

    std::string sql_str(sql);
    if (sqlite3_exec(db_.get(), sql_str.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK)
    {
        Log::Trace("Sqlite3::Execute: sqlite3_exec failed");
        return std::unexpected(SqlError::Sql_ExecFailed);
    }
    Log::Trace("Sqlite3::Execute: ok");
    return {};
}

std::expected<Sqlite3::StmtPtr, SqlError> Sqlite3::Prepare(std::string_view sql) const
{
    Log::Trace("Sqlite3::Prepare: {} bytes", sql.size());
    if (!db_)
    {
        Log::Trace("Sqlite3::Prepare: db closed");
        return std::unexpected(SqlError::Sql_Closed);
    }

    sqlite3_stmt* raw_stmt = nullptr;
    if (sqlite3_prepare_v2(db_.get(), sql.data(), static_cast<int>(sql.size()), &raw_stmt, nullptr) != SQLITE_OK)
    {
        Log::Trace("Sqlite3::Prepare: sqlite3_prepare_v2 failed");
        return std::unexpected(SqlError::Sql_PrepareFailed);
    }
    Log::Trace("Sqlite3::Prepare: ok");
    return StmtPtr(raw_stmt, sqlite3_finalize);
}

}