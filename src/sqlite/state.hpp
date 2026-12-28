#ifndef REFQL_SQLITE_STATE_H
#define REFQL_SQLITE_STATE_H

#include <refql/error.hpp>
#include <refql/refql.hpp>

#include <sqlite3.h>

#include <array>
#include <cstdint>
#include <memory>
#include <utility>

#include "../sql/savepoints.hpp"

namespace refql::sqlite::detail {

enum class hook { progress, commit, rollback, update, trace, count };

struct opening_config;

struct connection_state
{
    // Declared first so capacity is released after native teardown.
    std::shared_ptr<void> pool_slot;
    std::shared_ptr<const opening_config> config;
    sql::savepoints marks;
    bool transaction_active() const noexcept;
    bool savepoint_busy() const noexcept { return rowid_busy; }
    result<void> savepoint_command(const std::string& sql);
    bool cleanup_command(const std::string& sql) noexcept;

    REFQL_COPY_PROTECTOR(connection_state);
    REFQL_MOVE_PROTECTOR(connection_state);
    connection_state() = default;
    ~connection_state() noexcept
    {
        if (db)
            sqlite3_close_v2(db);
    }

    sqlite3* db = nullptr;
    int initial_busy_timeout = 0;
    bool has_guard = false;
    bool rowid_busy = false;
    bool backup_target = false;
    bool persistent_callbacks = false;
    std::array<bool, static_cast<std::size_t>(hook::count)> hooks{};
};

enum class phase
{
    ready,
    row,
    finished,
};

struct statement_state
{
    REFQL_COPY_PROTECTOR(statement_state);
    REFQL_MOVE_PROTECTOR(statement_state);

    explicit statement_state(std::shared_ptr<connection_state> owner)
        : connection(std::move(owner))
    { }

    // SQLite resets even when it reports the previous step's error.
    int reset() noexcept
    {
        ++generation;
        ++execution;
        status = phase::ready;
        return sqlite3_reset(stmt);
    }

    ~statement_state() noexcept { sqlite3_finalize(stmt); }

    std::shared_ptr<connection_state> connection;
    sqlite3_stmt* stmt = nullptr;
    phase status = phase::ready;
    std::uint64_t generation = 0;
    std::uint64_t execution = 0;
};

refql::unexpected<error> failure(int code, const char* operation, const char* message);
refql::unexpected<error> native_error(sqlite3* db, int code, const char* operation);
result<void> check(sqlite3* db, int code, const char* operation);

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_STATE_H
