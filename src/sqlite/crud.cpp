#include <refql/sqlite/operations.hpp>

#include "identifier.hpp"
#include "state.hpp"

namespace refql::sqlite {

namespace {

using detail::quote_identifier;

// Qualify reads to prevent a missing quoted column becoming a string literal
// on SQLite builds that accept double-quoted strings. Target main like validation.
std::string target(table_metadata table)
{
    return "main." + quote_identifier(table.name);
}

std::string key_name(table_metadata table)
{
    return quote_identifier(table.columns[table.key_index].name);
}

std::string predicate(table_metadata table)
{
    return " WHERE " + target(table) + "." + key_name(table) + " = ?";
}

std::string select_sql(table_metadata table)
{
    std::string projection;
    for (const auto& column : table.columns) {
        if (!projection.empty())
            projection += ", ";
        const auto quoted = quote_identifier(column.name);
        projection += "t." + quoted + " AS " + quoted;
    }
    return "SELECT " + projection + " FROM " + target(table) + " AS t";
}

std::string insert_sql(table_metadata table)
{
    std::string sql = "INSERT INTO " + target(table);
    std::string names;
    std::string values;
    for (const auto& column : table.columns) {
        if (column.generated)
            continue;
        if (!names.empty()) {
            names += ", ";
            values += ", ";
        }
        names += quote_identifier(column.name);
        values += '?';
    }
    if (names.empty())
        sql += " DEFAULT VALUES";
    else
        sql += " (" + names + ") VALUES (" + values + ")";
    return sql + " RETURNING " + quote_identifier(table.name) + "." + key_name(table);
}

// Consume the statement through SQLITE_DONE. A first RETURNING row alone
// cannot establish that the statement completed successfully.
result<void> read_one(statement& stmt, operation_callback<const row_view> read, bool required)
{
    auto row = stmt.step();
    if (!row)
        return std::unexpected(std::move(row.error()));
    if (!*row) {
        if (required)
            return detail::failure(SQLITE_CONSTRAINT, "insert", "expected one inserted row");
        return {};
    }
    auto decoded = read(**row);
    auto end = stmt.step();
    if (!end)
        return std::unexpected(std::move(end.error()));
    if (*end)
        return detail::failure(SQLITE_MISMATCH, required ? "insert" : "find",
                               "multiple rows for a single key");
    return decoded;
}

result<std::int64_t> modify(connection& db, const std::string& sql,
                            operation_callback<statement> write)
{
    auto stmt = db.prepare(sql);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    if (auto bound = write(*stmt); !bound)
        return std::unexpected(std::move(bound.error()));
    if (auto done = stmt->execute(); !done)
        return std::unexpected(std::move(done.error()));
    return sqlite3_changes64(db.handle());
}

} // namespace

result<void> execute_insert(connection& db, insert_request<statement, row_view> request)
{
    auto stmt = db.prepare(insert_sql(request.table));
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    if (auto bound = request.write(*stmt); !bound)
        return bound;
    return read_one(*stmt, request.read_key, true);
}

result<void> execute_find(connection& db, find_request<statement, row_view> request)
{
    auto stmt = db.prepare(select_sql(request.table) + " WHERE t." + key_name(request.table) + " = ?");
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    if (auto bound = request.write_key(*stmt); !bound)
        return bound;
    return read_one(*stmt, request.read, false);
}

result<void> execute_list(connection& db, list_request<row_view> request)
{
    auto stmt = db.prepare(select_sql(request.table));
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    for (;;) {
        auto row = stmt->step();
        if (!row)
            return std::unexpected(std::move(row.error()));
        if (!*row)
            return {};
        if (auto decoded = request.read(**row); !decoded)
            return decoded;
    }
}

result<std::int64_t> execute_update(connection& db, update_request<statement> request)
{
    const auto table = request.table;
    std::string assignments;
    for (const auto& column : table.columns) {
        if (column.primary_key)
            continue;
        if (!assignments.empty())
            assignments += ", ";
        assignments += quote_identifier(column.name) + " = ?";
    }
    return modify(db, "UPDATE " + target(table) + " SET " + assignments + predicate(table),
                  request.write);
}

result<std::int64_t> execute_erase(connection& db, erase_request<statement> request)
{
    return modify(db, "DELETE FROM " + target(request.table) + predicate(request.table),
                  request.write_key);
}

} // namespace refql::sqlite
