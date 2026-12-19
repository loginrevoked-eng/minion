#ifndef SQLDB_HPP
#define SQLDB_HPP

#include <expected>
#include <filesystem>
#include <memory>
#include <sqlite3.h>
#include <string>
#include <string_view>

namespace Node::Database
{

enum class SqlError
{
    Sql_Ok = 0,
    Sql_OpenFailed,
    Sql_Closed,
    Sql_PrepareFailed,
    Sql_ExecFailed
};

class Sqlite3
{
public:
    using StmtPtr = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

    static std::expected<Sqlite3, SqlError> Open(const std::filesystem::path& db_path);

    bool IsOpen() const noexcept;
    sqlite3* Raw() const noexcept;
    std::expected<void, SqlError> Execute(std::string_view sql) const;
    std::expected<StmtPtr, SqlError> Prepare(std::string_view sql) const;

private:
    using DbPtr = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;

    explicit Sqlite3(DbPtr db) noexcept;

    DbPtr db_;
};

}

#endif
