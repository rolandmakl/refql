#ifndef REFQL_SQLITE_ROWID_H
#define REFQL_SQLITE_ROWID_H

#include <refql/sqlite/connection.hpp>

namespace refql::sqlite::detail {

constexpr bool ordinary_table(std::string_view type, bool without_rowid, bool strict)
{
    return type == "table" && !without_rowid && !strict;
}

constexpr bool integer_primary_key(std::string_view declared, int position)
{
    return declared == "INTEGER" && position == 1;
}

// A separate primary-key index rules out the column-level PRIMARY KEY DESC
// exception. Check the actual schema again in each execution's transaction.
result<statement> prepare_rowid_check(connection& db, std::string_view table);
result<void> verify_rowid_key(statement& check, std::string_view key);

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_ROWID_H
