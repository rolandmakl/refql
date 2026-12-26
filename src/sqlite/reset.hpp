#ifndef REFQL_SQLITE_RESET_H
#define REFQL_SQLITE_RESET_H

#include <refql/sqlite/statement.hpp>
#include "state.hpp"

namespace refql::sqlite::detail {

// The execution already reports step errors. Reset without constructing a
// second diagnostic (or allocating in a destructor) even on partial binds.
struct reset_guard
{
    statement& stmt;
    ~reset_guard() noexcept
    {
        if (stmt.handle()) {
            (void)stmt.state_->reset();
            sqlite3_clear_bindings(stmt.handle());
        }
    }
};

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_RESET_H
