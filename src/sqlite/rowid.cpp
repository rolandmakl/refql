#include <refql/sqlite/operations.hpp>

#include "reset.hpp"
#include "rowid.hpp"

namespace refql::sqlite {

namespace {

constexpr auto operation = "insert_many";

refql::unexpected<error> at_input(std::size_t index, error cause)
{
    cause.message = "input " + std::to_string(index) + ": " + cause.message;
    return refql::unexpected(std::move(cause));
}

result<void> require_transaction(sqlite3* db)
{
    if (!db || sqlite3_get_autocommit(db))
        return detail::failure(SQLITE_MISUSE, operation, "rowid keys require an active transaction");
    return {};
}

} // namespace

namespace detail {

result<statement> prepare_rowid_check(connection& db, std::string_view table)
{
    // Reading main.sqlite_schema establishes a snapshot even in a deferred
    // transaction. Limit inspection to the key, independent of other columns.
    auto check = db.prepare(R"(
        SELECT t.type, t.wr, t.strict, f.name, upper(f.type), f.pk, f.hidden,
               EXISTS(SELECT 1 FROM main.pragma_index_list(?1, 'main') WHERE origin = 'pk')
        FROM main.sqlite_schema s
        JOIN main.pragma_table_list(?1) t ON t.name = s.name
        JOIN main.pragma_table_xinfo(?1, 'main') f ON f.pk > 0
        WHERE s.name = ?1 COLLATE NOCASE AND s.type = 'table' AND t.schema = 'main'
    )");
    if (!check)
        return check;
    if (auto bound = check->bind(1, table); !bound)
        return refql::unexpected(std::move(bound.error()));
    return check;
}

static result<void> inspect_key(statement& check, std::string_view key)
{
    auto mismatch = [] {
        return failure(SQLITE_MISMATCH, operation, "generated key must alias the rowid of an ordinary main table");
    };
    auto row = check.step();
    if (!row)
        return refql::unexpected(std::move(row.error()));
    if (!*row)
        return mismatch();
    auto& fields = **row;
    auto type = fields.text(0);
    auto name = fields.text(3);
    auto declared = fields.text(4);
    if (!type || !name || !declared || !ordinary_table(*type, fields.integer(1) != 0, fields.integer(2) != 0)
        || *name != key || !integer_primary_key(*declared, fields.integer(5).value_or(0))
        || fields.integer(6) != 0 || fields.integer(7) != 0)
        return mismatch();
    auto end = check.step();
    if (!end)
        return refql::unexpected(std::move(end.error()));
    if (*end)
        return mismatch();
    return {};
}

result<void> verify_rowid_key(statement& check, std::string_view key)
{
    // Reset even after an incompatible schema, retaining the bound table name.
    auto valid = inspect_key(check, key);
    auto reset = check.reset();
    if (!valid)
        return valid;
    return reset;
}

} // namespace detail

result<rowid_insert> prepare_ordered_insert(connection& db, table_metadata table, rowid_keys, ordered_use use)
{
    if (use == ordered_use::immediate) {
        if (auto active = require_transaction(db.handle()); !active)
            return refql::unexpected(std::move(active.error()));
    }
    if (table.key_index >= table.columns.size() || !table.columns[table.key_index].generated)
        return detail::failure(SQLITE_MISMATCH, operation, "expected a generated key");
    auto insert = prepare_bulk_insert(db, table, 1, bulk_output::count);
    if (!insert)
        return refql::unexpected(std::move(insert.error()));
    auto check = detail::prepare_rowid_check(db, table.name);
    if (!check)
        return refql::unexpected(std::move(check.error()));
    return rowid_insert(std::move(*insert), std::move(*check), table.columns[table.key_index].name);
}

result<void> execute_ordered_insert(rowid_insert& plan, ordered_insert_request<statement, rowid_result> request)
{
    return plan.execute(request);
}

result<void> rowid_insert::execute(ordered_insert_request<statement, rowid_result> request)
{
    if (!insert_.handle())
        return detail::failure(SQLITE_MISUSE, operation, "unavailable rowid insert");
    auto& session = *insert_.state_->connection;
    auto* db = session.db;
    if (auto active = require_transaction(db); !active)
        return active;

    if (session.rowid_busy)
        return detail::failure(SQLITE_BUSY, operation, "rowid insert in progress");
    if (auto valid = detail::verify_rowid_key(check_, key_); !valid)
        return valid;

    session.rowid_busy = true;
    struct release
    {
        detail::connection_state& session;
        ~release()
        {
            session.rowid_busy = false;
            session.marks.cleanup(session);
        }
    } guard{session};

    for (std::size_t i = 0; i < request.count; ++i) {
        detail::reset_guard clear{insert_};
        indexed_input<statement> slot{i, insert_};
        if (auto bound = request.write(slot); !bound)
            return at_input(i, std::move(bound.error()));

        // A codec may have released the caller's transaction guard.
        if (sqlite3_get_autocommit(db))
            return detail::failure(SQLITE_ABORT, operation, "transaction ended during binding");
        auto* stmt = insert_.handle();
        if (!stmt || sqlite3_column_count(stmt))
            return detail::failure(SQLITE_MISUSE, operation, "expected an insert without result columns");
        // Only this private VM may step while the session is reserved. The
        // reset guard restores its ready state on every exit.
        const int rc = sqlite3_step(stmt);
        if (rc != SQLITE_DONE)
            return at_input(i, detail::native_error(db, rc, operation).error());
        if (sqlite3_changes64(db) != 1)
            return at_input(i, detail::failure(SQLITE_CONSTRAINT, operation, "expected one inserted row").error());
        const rowid_result key{sqlite3_last_insert_rowid(db)};
        if (auto read = request.read_key(key); !read)
            return at_input(i, std::move(read.error()));
    }
    return {};
}

} // namespace refql::sqlite
