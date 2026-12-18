#include "select.hpp"
#include "state.hpp"

namespace refql::postgres {
namespace {

using detail::quote_identifier;
using detail::target;

std::string key_name(table_metadata table)
{
    return quote_identifier(table.columns[table.key_index].name);
}

result<result_buffer> execute(connection& db, const std::string& sql, operation_callback<parameter_list> write)
{
    parameter_list params;
    if (auto status = write(params); !status)
        return std::unexpected(status.error());
    return db.execute(sql, params);
}

result<std::int64_t> affected(const result_buffer& data)
{
    return data.affected_rows();
}

} // namespace

result<void> execute_insert(connection& db, insert_request<parameter_list, row_view> request)
{
    auto table = request.table;
    std::string sql = "INSERT INTO " + target(table);
    std::string names;
    std::string values;
    int slot = 0;
    for (const auto& column : table.columns) {
        if (column.generated)
            continue;
        if (slot) {
            names += ", ";
            values += ", ";
        }
        names += quote_identifier(column.name);
        values += "$" + std::to_string(++slot);
    }
    if (!slot)
        sql += " DEFAULT VALUES";
    else
        sql += " (" + names + ") VALUES (" + values + ")";
    auto rows = execute(db, sql + " RETURNING " + key_name(table), request.write);
    if (!rows)
        return std::unexpected(rows.error());
    if (rows->row_count() != 1)
        return detail::failure("insert", "expected one returned key");
    return detail::read_all(*rows, request.read_key);
}

result<void> execute_find(connection& db, find_request<parameter_list, row_view> request)
{
    auto sql = detail::select_sql(request.table) + " WHERE t." + key_name(request.table) + " = $1";
    auto rows = execute(db, sql, request.write_key);
    if (!rows)
        return std::unexpected(rows.error());
    if (rows->row_count() > 1)
        return detail::failure("find", "multiple rows for a single key");
    return detail::read_all(*rows, request.read);
}

result<void> execute_list(connection& db, list_request<row_view> request)
{
    auto rows = db.execute(detail::select_sql(request.table));
    if (!rows)
        return std::unexpected(rows.error());
    return detail::read_all(*rows, request.read);
}

result<std::int64_t> execute_update(connection& db, update_request<parameter_list> request)
{
    auto table = request.table;
    std::string sql = "UPDATE " + target(table) + " SET ";
    int slot = 0;
    for (const auto& column : table.columns) {
        if (column.primary_key)
            continue;
        if (slot)
            sql += ", ";
        sql += quote_identifier(column.name) + " = $" + std::to_string(++slot);
    }
    sql += " WHERE " + key_name(table) + " = $" + std::to_string(++slot);
    return execute(db, sql, request.write).and_then(affected);
}

result<std::int64_t> execute_erase(connection& db, erase_request<parameter_list> request)
{
    auto sql = "DELETE FROM " + target(request.table) + " WHERE " + key_name(request.table) + " = $1";
    return execute(db, sql, request.write_key).and_then(affected);
}

} // namespace refql::postgres
