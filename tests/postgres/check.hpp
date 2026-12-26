#ifndef REFQL_POSTGRES_TEST_CHECK_H
#define REFQL_POSTGRES_TEST_CHECK_H

#include <refql/postgres.hpp>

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
                  << " (" << err.sqlstate << ") " << err.message << '\n';
        std::exit(EXIT_FAILURE);
    }
    return std::move(result).value();
}

inline refql::postgres::connection open()
{
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    if (!info || !*info)
        std::exit(77);
    return require(refql::postgres::connection::open(info));
}

} // namespace test

#define CHECK(expr) test::check(static_cast<bool>(expr), #expr)

#endif // REFQL_POSTGRES_TEST_CHECK_H
