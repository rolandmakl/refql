#include <limits>
#include <refql/sqlite/connection.hpp>

#include "aggregate.hpp"
#include "state.hpp"

namespace refql::sqlite {

result<connection> connection::open(std::string_view path)
{
    if (path.contains('\0'))
        return detail::failure(SQLITE_MISUSE, "open", "embedded NUL in database path");

    auto state = std::make_shared<detail::connection_state>();
    int rc = sqlite3_open(std::string(path).c_str(), &state->db);
    if (rc != SQLITE_OK)
        return detail::native_error(state->db, rc, "open");

    rc = sqlite3_extended_result_codes(state->db, 1);
    if (rc != SQLITE_OK)
        return detail::native_error(state->db, rc, "extended_result_codes");
    int enabled = 0;
    rc = sqlite3_db_config(state->db, SQLITE_DBCONFIG_ENABLE_FKEY, 1, &enabled);
    if (rc != SQLITE_OK)
        return detail::native_error(state->db, rc, "enable foreign keys");
    if (!enabled)
        return detail::failure(SQLITE_ERROR, "open", "SQLite foreign keys unavailable");

    if (auto checked = detail::register_aggregate_check(state->db); !checked)
        return std::unexpected(std::move(checked.error()));

    return connection(std::move(state));
}

sqlite3* connection::handle() const noexcept
{
    return state_ ? state_->db : nullptr;
}

result<void> connection::close()
{
    if (!state_)
        return {};
    if (state_.use_count() != 1)
        return detail::failure(SQLITE_BUSY, "close", "outstanding statement or transaction");

    if (const int rc = sqlite3_close(state_->db); rc != SQLITE_OK)
        return detail::native_error(state_->db, rc, "close");
    state_->db = nullptr;
    state_.reset();
    return {};
}

result<statement> connection::prepare(std::string_view sql)
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "prepare", "connection is closed");
    if (state_->rowid_busy)
        return detail::failure(SQLITE_BUSY, "prepare", "rowid insert in progress");
    if (sql.empty() || sql.contains('\0'))
        return detail::failure(SQLITE_MISUSE, "prepare", "empty SQL or embedded NUL");
    if (sql.size() > std::numeric_limits<int>::max())
        return detail::failure(SQLITE_TOOBIG, "prepare", "SQL exceeds SQLite length range");

    auto prepared = std::make_shared<detail::statement_state>(state_);
    const char* tail = nullptr;
    const int rc = sqlite3_prepare_v2(state_->db, sql.data(), static_cast<int>(sql.size()),
                                      &prepared->stmt, &tail);
    if (rc != SQLITE_OK)
        return detail::native_error(state_->db, rc, "prepare");
    if (!prepared->stmt || sql.substr(tail - sql.data()).find_first_not_of(" \t\r\n\f") != sql.npos)
        return detail::failure(SQLITE_MISUSE, "prepare", "expected exactly one SQL statement");
    return statement(std::move(prepared));
}

result<void> connection::execute(std::string_view sql)
{
    return prepare(sql).and_then([](statement&& stmt) { return stmt.execute(); });
}

} // namespace refql::sqlite
