#ifndef REFQL_DRIVER_QUERY_H
#define REFQL_DRIVER_QUERY_H

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#ifdef DB_sqlite
#include <refql/sqlite.hpp>
#include "../tests/shared/temporary_directory.hpp"
namespace driver = refql::sqlite;
#else
#include <refql/postgres.hpp>
namespace driver = refql::postgres;
#endif

namespace {

template<class T>
T take(refql::result<T> result)
{
    if (!result)
        throw std::runtime_error(result.error().operation + " " + result.error().message);
    return std::move(result).value();
}

[[maybe_unused]] refql::result<int> query(driver::connection& db)
{
#ifdef DB_sqlite
    auto stmt = db.prepare("SELECT 1");
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    auto row = stmt->step();
    if (!row)
        return refql::unexpected(std::move(row.error()));
    if (!*row)
        throw std::runtime_error("missing SQLite row");
    return refql::sqlite::read_value<int>(**row, 0);
#else
    auto rows = db.execute("SELECT 1");
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    return refql::postgres::read_value<int>(take(rows->row(0)), 0);
#endif
}

} // namespace

#endif // REFQL_DRIVER_QUERY_H
