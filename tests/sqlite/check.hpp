#ifndef REFQL_SQLITE_TEST_CHECK_H
#define REFQL_SQLITE_TEST_CHECK_H

#include <refql/sqlite.hpp>
#include <sqlite3.h>

#include <cstdlib>
#include <iostream>
#include <source_location>

namespace test {

inline void check(bool passed, const char* expression,
                  std::source_location where = std::source_location::current())
{
    if (!passed) {
        std::cerr << where.file_name() << ':' << where.line() << ": " << expression << '\n';
        std::exit(EXIT_FAILURE);
    }
}

template<class T>
T require(refql::result<T> result, std::source_location where = std::source_location::current())
{
    if (!result) {
        auto& err = result.error();
        std::cerr << where.file_name() << ':' << where.line() << ": " << err.operation
                  << " (" << err.extended_code << ") " << err.message << '\n';
        std::exit(EXIT_FAILURE);
    }
    return std::move(result).value();
}

inline refql::sqlite::row_view next(refql::sqlite::statement& stmt,
                                    std::source_location where = std::source_location::current())
{
    auto row = require(stmt.step(), where);
    check(row.has_value(), "expected a row", where);
    return *row;
}

} // namespace test

// Unlike assert(), checks still evaluate their arguments in Release builds.
#define CHECK(expr) test::check(static_cast<bool>(expr), #expr)

#endif // REFQL_SQLITE_TEST_CHECK_H
