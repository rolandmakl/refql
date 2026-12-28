#include <refql/sqlite/operations.hpp>

#include "identifier.hpp"
#include "select.hpp"
#include "../sql/find.hpp"
#include "../sql/crud.hpp"
#include "../sql/mutation.hpp"
#include "reset.hpp"

namespace refql::sqlite {

namespace {

std::string insert_sql(table_metadata table, std::size_t count = 1, bulk_output output = bulk_output::keys)
{
    return sql::insert(table, "main.", count,
        [](sql::builder& out, std::size_t) { out.append("?"); },
        [&](sql::builder& out) {
            if (output == bulk_output::keys)
                sql::returning_key(out, table, true);
        });
}

// Consume the statement through SQLITE_DONE. A first RETURNING row alone
// cannot establish that the statement completed successfully.
result<void> read_one(statement& stmt, operation_callback<const row_view> read, bool required)
{
    auto row = stmt.step();
    if (!row)
        return refql::unexpected(std::move(row.error()));
    if (!*row) {
        if (required)
            return detail::failure(SQLITE_CONSTRAINT, "insert", "expected one inserted row");
        return {};
    }
    auto decoded = read(**row);
    auto end = stmt.step();
    if (!end)
        return refql::unexpected(std::move(end.error()));
    if (*end)
        return detail::failure(SQLITE_MISMATCH, required ? "insert" : "find",
                               "multiple rows for a single key");
    return decoded;
}

std::string change_sql(table_metadata table, bool update)
{
    sql::builder out(80 + table.columns.size() * 24);
    out.append(update ? "UPDATE main." : "DELETE FROM main.").identifier(table.name);
    if (update) {
        bool first = true;
        for (const auto& column : table.columns) {
            if (column.primary_key)
                continue;
            out.append(first ? " SET " : ", ").identifier(column.name).append(" = ?");
            first = false;
        }
    }
    bool first = true;
    for (auto i : table.key()) {
        out.append(first ? " WHERE main." : " AND main.").identifier(table.name).append(".");
        out.identifier(table.columns[i].name).append(" = ?");
        first = false;
    }
    return std::move(out).finish();
}

result<std::int64_t> modify(statement& stmt, operation_callback<statement> write)
{
    if (auto bound = write(stmt); !bound)
        return refql::unexpected(std::move(bound.error()));
    if (auto done = stmt.execute(); !done)
        return refql::unexpected(std::move(done.error()));
    return sqlite3_changes64(sqlite3_db_handle(stmt.handle()));
}

result<void> run(statement& stmt, insert_request<statement, row_view> request)
{
    if (auto bound = request.write(stmt); !bound)
        return bound;
    return read_one(stmt, request.read_key, true);
}

result<void> run(statement& stmt, find_request<statement, row_view> request)
{
    if (auto bound = request.write_key(stmt); !bound)
        return bound;
    return read_one(stmt, request.read, false);
}

result<void> run(statement& stmt, list_request<row_view> request)
{
    return detail::statement_reader::read_all(stmt, request.read);
}

result<std::int64_t> run(statement& stmt, update_request<statement> request)
{
    return modify(stmt, request.write);
}

result<std::int64_t> run(statement& stmt, erase_request<statement> request)
{
    return modify(stmt, request.write_key);
}

} // namespace

result<statement> prepare_mutation_handle(connection& db, mutation_description query)
{
    if (!db.handle())
        return detail::failure(SQLITE_MISUSE, "prepare", "connection is closed");
    auto maximum = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    auto text = sql::mutation_sql(query, "main.", '?', maximum, SQLITE_MISUSE, SQLITE_TOOBIG);
    if (!text)
        return refql::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<std::int64_t> execute_mutation(connection& db, mutation_request<statement> request)
{
    return prepare_mutation_handle(db, request.query).and_then(
        [&](statement&& stmt) { return modify(stmt, request.write); });
}

result<std::int64_t> execute_mutation(statement& stmt, mutation_request<statement> request)
{
    detail::reset_guard reset{stmt};
    return modify(stmt, request.write);
}

result<void> execute_bulk_find(statement& stmt, bulk_find_request<statement, row_view> request)
{
    return sql::read_matches(stmt, request);
}

change_limits bulk_change_limits(connection& db, table_metadata table, crud_operation kind)
{
    if (!db.handle())
        return {};
    const auto columns = kind == crud_operation::erase ? table.key().size() : table.columns.size();
    const auto limit = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    if (kind == crud_operation::find && !table.key().empty())
        return {static_cast<std::size_t>(limit) / table.key().size(), 128};
    // Rebinding one statement avoids constructing a VALUES table in SQLite.
    return {columns <= static_cast<std::size_t>(limit) ? 1u : 0u, 1};
}

result<statement> prepare_bulk_change(connection& db, table_metadata table, crud_operation kind, std::size_t count)
{
    if (kind == crud_operation::find && count && count <= bulk_change_limits(db, table, kind).maximum
        && table.key_index < table.columns.size()) {
        return db.prepare(sql::bulk_find(table, "main.", count, '?'));
    }
    if (count != 1 || (kind != crud_operation::update && kind != crud_operation::erase))
        return detail::failure(SQLITE_MISUSE, "prepare", "invalid bulk change");
    return prepare_crud(db, table, kind);
}

std::size_t preferred_bulk_insert_size(connection&, table_metadata, bulk_output)
{
    return 128;
}

std::size_t bulk_insert_limit(connection& db, table_metadata table)
{
    return bulk_insert_limit(db, table, bulk_output::keys);
}

result<statement> prepare_bulk_insert(connection& db, table_metadata table, std::size_t count)
{
    return prepare_bulk_insert(db, table, count, bulk_output::keys);
}

std::size_t bulk_insert_limit(connection& db, table_metadata table, bulk_output output)
{
    if (!db.handle())
        return 0;
    const bool generated = table.columns[table.key_index].generated;
    const auto width = table.columns.size() - generated;
    if (!width || (generated && output == bulk_output::keys))
        return 1; // DEFAULT VALUES or one returned key per input
    return sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1) / width;
}

result<statement> prepare_bulk_insert(connection& db, table_metadata table, std::size_t count, bulk_output output)
{
    if (!count || count > bulk_insert_limit(db, table, output))
        return detail::failure(SQLITE_RANGE, "insert_many", "invalid row count or parameter limit");
    return db.prepare(insert_sql(table, count, output));
}

result<std::int64_t> execute_bulk_insert_without_keys(statement& stmt, bulk_count_request<statement> request)
{
    detail::reset_guard reset{stmt};
    return modify(stmt, request.write);
}

result<std::int64_t> execute_bulk_insert_without_keys(connection& db, bulk_count_request<statement> request)
{
    auto stmt = prepare_bulk_insert(db, request.table, request.count, bulk_output::count);
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    return modify(*stmt, request.write);
}

result<void> execute_bulk_insert(statement& stmt, bulk_insert_request<statement, row_view> request)
{
    detail::reset_guard reset{stmt};
    if (auto bound = request.write(stmt); !bound)
        return bound;
    // Finish RETURNING even after a codec failure, just like a single insert.
    result<void> status;
    for (;;) {
        auto row = stmt.step();
        if (!row)
            return refql::unexpected(std::move(row.error()));
        if (!*row)
            return status;
        if (status)
            status = request.read_key(**row);
    }
}

result<void> execute_bulk_insert(connection& db, bulk_insert_request<statement, row_view> request)
{
    auto stmt = prepare_bulk_insert(db, request.table, request.count);
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    return execute_bulk_insert(*stmt, request);
}

result<statement> prepare_crud(connection& db, table_metadata table, crud_operation kind)
{
    switch (kind) {
    case crud_operation::insert: return db.prepare(insert_sql(table));
    case crud_operation::find: return db.prepare(sql::select_record(table, "main.", true, "?"));
    case crud_operation::list: return db.prepare(sql::select_record(table, "main.", true, {}));
    case crud_operation::update: return db.prepare(change_sql(table, true));
    case crud_operation::erase: return db.prepare(change_sql(table, false));
    }
    return detail::failure(SQLITE_MISUSE, "prepare", "unknown CRUD operation");
}

result<void> execute_insert(statement& stmt, insert_request<statement, row_view> request)
{
    detail::reset_guard reset{stmt};
    return run(stmt, request);
}

result<void> execute_find(statement& stmt, find_request<statement, row_view> request)
{
    detail::reset_guard reset{stmt};
    return run(stmt, request);
}

result<void> execute_list(statement& stmt, list_request<row_view> request)
{
    detail::reset_guard reset{stmt};
    return run(stmt, request);
}

result<std::int64_t> execute_update(statement& stmt, update_request<statement> request)
{
    detail::reset_guard reset{stmt};
    return run(stmt, request);
}

result<std::int64_t> execute_erase(statement& stmt, erase_request<statement> request)
{
    detail::reset_guard reset{stmt};
    return run(stmt, request);
}

result<void> execute_insert(connection& db, insert_request<statement, row_view> request)
{
    return prepare_crud(db, request.table, crud_operation::insert).and_then(
        [&](statement&& stmt) { return run(stmt, request); });
}

result<void> execute_find(connection& db, find_request<statement, row_view> request)
{
    return prepare_crud(db, request.table, crud_operation::find).and_then(
        [&](statement&& stmt) { return run(stmt, request); });
}

result<void> execute_list(connection& db, list_request<row_view> request)
{
    return prepare_crud(db, request.table, crud_operation::list).and_then(
        [&](statement&& stmt) { return run(stmt, request); });
}

result<std::int64_t> execute_update(connection& db, update_request<statement> request)
{
    return prepare_crud(db, request.table, crud_operation::update).and_then(
        [&](statement&& stmt) { return run(stmt, request); });
}

result<std::int64_t> execute_erase(connection& db, erase_request<statement> request)
{
    return prepare_crud(db, request.table, crud_operation::erase).and_then(
        [&](statement&& stmt) { return run(stmt, request); });
}

} // namespace refql::sqlite
