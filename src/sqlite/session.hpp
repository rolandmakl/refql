#ifndef REFQL_SQLITE_SESSION_H
#define REFQL_SQLITE_SESSION_H

#include <refql/sqlite/connection.hpp>
#include "state.hpp"

namespace refql::sqlite::detail {

struct session
{
    static const auto& state(const connection& db) { return db.state_; }

    static result<sqlite3*> get(const connection& db, const char* operation)
    {
        if (!db.state_)
            return failure(SQLITE_MISUSE, operation, "closed connection");
        if (db.state_->backup_target || db.state_->rowid_busy)
            return failure(SQLITE_BUSY, operation, "connection is reserved");
        return db.state_->db;
    }
};

inline bool valid_name(std::string_view value)
{
    return !value.empty() && value.find('\0') == value.npos;
}

inline result<void> rows(statement& stmt, auto visit)
{
    for (;;) {
        auto row = stmt.step();
        if (!row)
            return refql::unexpected(row.error());
        if (!*row)
            return {};
        auto status = visit(**row);
        if (!status)
            return status;
    }
}

template<class T>
result<T> scalar(statement& stmt, auto read)
{
    auto row = stmt.step();
    if (!row)
        return refql::unexpected(row.error());
    if (!*row)
        return failure(SQLITE_ERROR, "scalar", "missing result");
    result<T> value = read(**row);
    if (!value)
        return value;
    auto end = stmt.step();
    if (!end)
        return refql::unexpected(end.error());
    if (*end)
        return failure(SQLITE_ERROR, "scalar", "unexpected extra result");
    return value;
}

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_SESSION_H
