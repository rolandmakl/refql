#include <algorithm>
#include <limits>
#include <refql/sqlite/connection.hpp>

#include "aggregate.hpp"
#include "session.hpp"

namespace refql::sqlite {

struct detail::opening_config
{
    std::string path;
    open_options options;
    bool strict;
};

connection_factory::connection_factory(std::string_view path)
    : config_(std::make_shared<detail::opening_config>(std::string(path), open_options{}, false)) {}

connection_factory::connection_factory(std::string_view path, open_options options)
    : config_(std::make_shared<detail::opening_config>(std::string(path), options, true)) {}

result<connection> connection::open(std::string_view path)
{
    return connection_factory(path).open();
}

result<connection> connection::open(std::string_view path, open_options options)
{
    return connection_factory(path, options).open();
}

result<connection> connection_factory::open() const
{
    if (!config_)
        return detail::failure(SQLITE_MISUSE, "open", "empty connection factory");
    const auto& [path, options, strict] = *config_;
    if (path.find('\0') != path.npos)
        return detail::failure(SQLITE_MISUSE, "open", "embedded NUL in database path");

    auto state = std::make_shared<detail::connection_state>();
    int flags = options.uri ? SQLITE_OPEN_URI : 0;
    switch (options.access) {
    case access_mode::read_only: flags |= SQLITE_OPEN_READONLY; break;
    case access_mode::read_write: flags |= SQLITE_OPEN_READWRITE; break;
    case access_mode::read_write_create: flags |= SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE; break;
    default: return detail::failure(SQLITE_MISUSE, "open", "invalid access mode");
    }
    const auto timeout = options.busy_timeout.count();
    if (timeout < 0 || !std::in_range<int>(timeout))
        return detail::failure(SQLITE_RANGE, "open", "timeout outside SQLite range");
    int rc = sqlite3_open_v2(path.c_str(), &state->db, flags, nullptr);
    if (rc != SQLITE_OK)
        return detail::native_error(state->db, rc, "open");

    rc = sqlite3_extended_result_codes(state->db, 1);
    if (rc != SQLITE_OK)
        return detail::native_error(state->db, rc, "extended_result_codes");
    if (strict && options.access != access_mode::read_only && sqlite3_db_readonly(state->db, "main") != 0)
        return detail::failure(SQLITE_READONLY, "open", "writable database required");
    state->initial_busy_timeout = static_cast<int>(timeout);
    if (timeout) {
        rc = sqlite3_busy_timeout(state->db, static_cast<int>(timeout));
        if (rc != SQLITE_OK)
            return detail::native_error(state->db, rc, "busy_timeout");
    }
    int enabled = 0;
    rc = sqlite3_db_config(state->db, SQLITE_DBCONFIG_ENABLE_FKEY, 1, &enabled);
    if (rc != SQLITE_OK)
        return detail::native_error(state->db, rc, "enable foreign keys");
    if (!enabled)
        return detail::failure(SQLITE_ERROR, "open", "SQLite foreign keys unavailable");

    if (auto checked = detail::register_aggregate_check(state->db); !checked)
        return refql::unexpected(std::move(checked.error()));

    // An in-memory image can later acquire a synthetic filename via deserialize.
    if (const auto* filename = sqlite3_db_filename(state->db, "main"); filename && *filename)
        state->config = config_;
    return connection(std::move(state));
}

result<connection_factory> connection::factory() const
{
    auto db = detail::session::get(*this, "factory");
    if (!db)
        return refql::unexpected(std::move(db.error()));
    const auto* filename = sqlite3_db_filename(*db, "main");
    if (!state_->config || !filename || !*filename)
        return detail::failure(SQLITE_MISUSE, "factory", "a file-backed main database is required");
    return connection_factory(state_->config);
}

result<connection> connection::reopen() const
{
    return factory().and_then([](const connection_factory& factory) { return factory.open(); });
}

std::pair<long, std::size_t> session_resources(const connection& db) noexcept
{
    const auto& state = detail::session::state(db);
    if (!state || !state->db)
        return {-1, 0};
    std::size_t statements = 0;
    for (auto* stmt = sqlite3_next_stmt(state->db, nullptr); stmt; stmt = sqlite3_next_stmt(state->db, stmt)) {
        if (sqlite3_stmt_busy(stmt))
            return {-1, 0};
        ++statements;
    }
    return {state.use_count(), statements};
}

session_status inspect_session(const connection& db) noexcept
{
    const auto& state = detail::session::state(db);
    if (!state || !state->db)
        return session_status::closed;
    if (state->backup_target || state->rowid_busy)
        return session_status::busy;
    if (state->marks.pending)
        return session_status::pending_cleanup;
    if (state->has_guard || !state->marks.stack.empty() || !sqlite3_get_autocommit(state->db))
        return session_status::in_transaction;
    if (state->persistent_callbacks || std::ranges::any_of(state->hooks, [](bool active) { return active; }))
        return session_status::callback_registered;
    if (state.use_count() > 1 || sqlite3_next_stmt(state->db, nullptr))
        return session_status::outstanding_resource;
    if (sqlite3_txn_state(state->db, nullptr) != SQLITE_TXN_NONE)
        return session_status::in_transaction;
    return session_status::idle;
}

sqlite3* connection::handle() const noexcept
{
    return state_ && !state_->backup_target ? state_->db : nullptr;
}

result<void> connection::close()
{
    if (!state_)
        return {};
    if (state_.use_count() != 1)
        return detail::failure(SQLITE_BUSY, "close", "outstanding connection resource");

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
    if (state_->rowid_busy || state_->backup_target)
        return detail::failure(SQLITE_BUSY, "prepare", "connection is reserved");
    if (sql.empty() || sql.find('\0') != sql.npos)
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

bool attach_pool_slot(connection& db, const std::shared_ptr<void>& slot) noexcept
{
    if (!db.state_ || db.state_->pool_slot)
        return false;
    db.state_->pool_slot = slot;
    return true;
}

result<void> pool_reset(connection& db)
{
    if (!pool_reusable(db))
        return detail::failure(SQLITE_BUSY, "pool_reset", "session is not idle");
    auto* handle = db.handle();
    int enabled = 0;
    int rc = sqlite3_db_config(handle, SQLITE_DBCONFIG_ENABLE_FKEY, 1, &enabled);
    if (rc != SQLITE_OK)
        return detail::native_error(handle, rc, "pool_reset");
    if (!enabled)
        return detail::failure(SQLITE_ERROR, "pool_reset", "SQLite foreign keys unavailable");
    return detail::check(handle, sqlite3_busy_timeout(handle, detail::session::state(db)->initial_busy_timeout),
                         "pool_reset");
}

result<void> pool_validate(connection& db)
{
    if (!pool_reusable(db))
        return detail::failure(SQLITE_BUSY, "pool_validate", "session is not idle");
    // Read the main schema, including the empty-database case.
    auto stmt = db.prepare("SELECT 1 FROM main.sqlite_schema LIMIT 1");
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    auto row = stmt->step();
    if (!row)
        return refql::unexpected(std::move(row.error()));
    return {};
}

} // namespace refql::sqlite
