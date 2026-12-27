#ifndef REFQL_EXAMPLE_COMMON_H
#define REFQL_EXAMPLE_COMMON_H

#include <cstdlib>
#include <iostream>
#include <stdexcept>

#ifdef EXAMPLE_POSTGRES
#include <refql/postgres.hpp>
namespace backend = refql::postgres;
#else
#include <refql/sqlite.hpp>
namespace backend = refql::sqlite;
#endif

namespace demo {

// Local application policy to keep the examples short. The library uses
// refql::expected. See basic/main.cpp for explicit error propagation.
template<class T>
T require(refql::result<T> result)
{
    if (!result)
        throw std::runtime_error(result.error().operation + " " + result.error().message);
    return std::move(result).value();
}

inline void check(bool valid)
{
    if (!valid)
        throw std::runtime_error("unexpected example result");
}

int run(auto example) try
{
#ifdef EXAMPLE_POSTGRES
    auto info = std::getenv("REFQL_EXAMPLE_POSTGRES");
    if (!info || !*info) {
        std::cerr << "Set REFQL_EXAMPLE_POSTGRES to a disposable database.\n";
        return 77;
    }
#else
    auto info = ":memory:";
#endif
    auto db = require(backend::connection::open(info));
    auto tx = require(db.begin_transaction());
    example(db);
    require(tx.rollback()); // Each example leaves the database as it found it.
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

} // namespace demo

#endif // REFQL_EXAMPLE_COMMON_H
