#include <algorithm>

#include "select.hpp"
#include "../sql/find.hpp"
#include "../sql/mutation.hpp"
#include "state.hpp"

namespace refql::postgres {
namespace {

using detail::quote_identifier;
using detail::target;

std::string key_name(table_metadata table)
{
    return quote_identifier(table.columns[table.key_index].name);
}

std::string insert_sql(table_metadata table, std::size_t count = 1, bulk_output output = bulk_output::keys)
{
    std::string sql = "INSERT INTO " + target(table);
    std::string names;
    for (const auto& column : table.columns) {
        if (column.generated)
            continue;
        if (!names.empty())
            names += ", ";
        names += quote_identifier(column.name);
    }
    if (names.empty()) {
        sql += " DEFAULT VALUES";
    } else {
        sql += " (" + names + ") VALUES ";
        const auto width = table.columns.size() - table.columns[table.key_index].generated;
        int slot = 0;
        for (std::size_t row = 0; row < count; ++row) {
            if (row)
                sql += ", ";
            sql += '(';
            for (std::size_t i = 0; i < width; ++i) {
                if (i)
                    sql += ", ";
                sql += "$" + std::to_string(++slot);
            }
            sql += ')';
        }
    }
    if (output == bulk_output::count)
        return sql;
    return sql + " RETURNING " + key_name(table);
}

std::string update_sql(table_metadata table)
{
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
    return sql;
}

std::string crud_sql(table_metadata table, crud_operation kind)
{
    switch (kind) {
    case crud_operation::insert: return insert_sql(table);
    case crud_operation::find: return detail::select_sql(table) + " WHERE t." + key_name(table) + " = $1";
    case crud_operation::list: return detail::select_sql(table);
    case crud_operation::update: return update_sql(table);
    case crud_operation::erase: return "DELETE FROM " + target(table) + " WHERE " + key_name(table) + " = $1";
    }
    return {};
}

result<result_buffer> submit(connection& db, table_metadata table, crud_operation kind,
                             const parameter_list& params)
{
    return db.execute(crud_sql(table, kind), params);
}

result<result_buffer> submit(prepared_statement& stmt, table_metadata, crud_operation,
                             const parameter_list& params)
{
    return stmt.execute(params);
}

result<result_buffer> execute(auto& target, table_metadata table, crud_operation kind,
                              operation_callback<parameter_list> write)
{
    parameter_list params;
    if constexpr (std::same_as<decltype(target), prepared_statement&>)
        params.reserve(target.parameter_count());
    else if (kind == crud_operation::insert)
        params.reserve(table.columns.size() - table.columns[table.key_index].generated);
    else if (kind == crud_operation::update)
        params.reserve(table.columns.size());
    if (auto status = write(params); !status)
        return std::unexpected(std::move(status.error()));
    return submit(target, table, kind, params);
}

result<void> run(auto& db, insert_request<parameter_list, row_view> request)
{
    auto rows = execute(db, request.table, crud_operation::insert, request.write);
    if (!rows)
        return std::unexpected(std::move(rows.error()));
    if (rows->row_count() != 1)
        return detail::failure("insert", "expected one returned key");
    return detail::read_all(*rows, request.read_key);
}

result<void> run(auto& db, find_request<parameter_list, row_view> request)
{
    auto rows = execute(db, request.table, crud_operation::find, request.write_key);
    if (!rows)
        return std::unexpected(std::move(rows.error()));
    if (rows->row_count() > 1)
        return detail::failure("find", "multiple rows for a single key");
    return detail::read_all(*rows, request.read);
}

result<void> run(auto& db, list_request<row_view> request)
{
    auto rows = submit(db, request.table, crud_operation::list, {});
    if (!rows)
        return std::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read, request.reserve);
}

result<std::int64_t> run(auto& db, update_request<parameter_list> request)
{
    return execute(db, request.table, crud_operation::update, request.write)
        .and_then(&result_buffer::affected_rows);
}

result<std::int64_t> run(auto& db, erase_request<parameter_list> request)
{
    return execute(db, request.table, crud_operation::erase, request.write_key)
        .and_then(&result_buffer::affected_rows);
}

result<result_buffer> submit_bulk(const auto& request, auto submit_group)
{
    parameter_list params;
    params.reserve(request.count * (request.table.columns.size()
                                   - request.table.columns[request.table.key_index].generated));
    if (auto status = request.write(params); !status)
        return std::unexpected(std::move(status.error()));
    return submit_group(params);
}

result<void> run_bulk(bulk_insert_request<parameter_list, row_view> request, auto submit_group)
{
    auto rows = submit_bulk(request, submit_group);
    if (!rows)
        return std::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read_key);
}

} // namespace

result<prepared_statement> prepare_mutation_handle(connection& db, mutation_description query)
{
    auto text = sql::mutation_sql(query, target(query.table), '$', 65535, -1, -1);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<std::int64_t> execute_mutation(connection& db, mutation_request<parameter_list> request)
{
    auto text = sql::mutation_sql(request.query, target(request.query.table), '$', 65535, -1, -1);
    if (!text)
        return std::unexpected(std::move(text.error()));
    parameter_list params;
    if (auto bound = request.write(params); !bound)
        return std::unexpected(std::move(bound.error()));
    return db.execute(*text, params).and_then(&result_buffer::affected_rows);
}

result<std::int64_t> execute_mutation(prepared_statement& stmt, mutation_request<parameter_list> request)
{
    parameter_list params;
    params.reserve(stmt.parameter_count());
    if (auto bound = request.write(params); !bound)
        return std::unexpected(std::move(bound.error()));
    return stmt.execute(params).and_then(&result_buffer::affected_rows);
}

result<void> execute_bulk_find(prepared_statement& stmt, bulk_find_request<parameter_list, row_view> request)
{
    return sql::read_matches(stmt, request);
}

change_limits bulk_change_limits(connection&, table_metadata table, crud_operation kind)
{
    const auto columns = kind == crud_operation::update ? table.columns.size() : 1;
    return {65535 / columns, std::clamp<std::size_t>(4096 / columns, 1, 512)};
}

result<prepared_statement> prepare_bulk_change(connection& db, table_definition table, crud_operation kind,
                                                std::size_t count)
{
    if (kind == crud_operation::find && count && count <= bulk_change_limits(db, table, kind).maximum
        && table.key_index < table.columns.size() && table.key_index < table.types.size()) {
        const auto type = detail::type_name(table.types[table.key_index]);
        return db.prepare(sql::bulk_find(table, target(table), count,
            [type](std::size_t slot) { return "$" + std::to_string(slot) + "::" + std::string(type); }));
    }
    if (!count || count > bulk_change_limits(db, table, kind).maximum
        || (kind != crud_operation::update && kind != crud_operation::erase))
        return detail::failure("prepare", "invalid bulk change");
    if (count == 1)
        return prepare_crud(db, table, kind);
    const auto key = key_name(table);
    if (kind == crud_operation::erase) {
        auto sql = "DELETE FROM " + target(table) + " WHERE " + key + " IN (";
        for (std::size_t i = 1; i <= count; ++i) {
            if (i > 1)
                sql += ", ";
            sql += "$" + std::to_string(i);
        }
        return db.prepare(sql + ")");
    }

    // VALUES has no target type context. Cast the first tuple and all later
    // placeholders explicitly, in the non-key-then-key order of record_writer.
    auto sql = "UPDATE " + target(table) + " AS t SET ";
    std::string aliases;
    for (const auto& column : table.columns) {
        if (column.primary_key)
            continue;
        auto name = quote_identifier(column.name);
        if (!aliases.empty())
            sql += ", ";
        sql += name + " = v." + name;
        aliases += name + ", ";
    }
    sql += " FROM (VALUES ";
    std::size_t slot = 0;
    auto parameter = [&](std::size_t i) {
        sql += "$" + std::to_string(++slot) + "::";
        sql += detail::type_name(table.types[i]);
    };
    for (std::size_t row = 0; row < count; ++row) {
        if (row)
            sql += ", ";
        sql += '(';
        for (std::size_t i = 0; i < table.columns.size(); ++i) {
            if (i == table.key_index)
                continue;
            parameter(i);
            sql += ", ";
        }
        parameter(table.key_index);
        sql += ')';
    }
    sql += ") AS v(" + aliases + key + ") WHERE t." + key + " = v." + key;
    return db.prepare(sql);
}

std::size_t preferred_bulk_insert_size(connection&, table_metadata table, bulk_output)
{
    // Bound the parse and bind work on wide rows independently of the protocol limit.
    const auto columns = table.columns.size() - table.columns[table.key_index].generated;
    return columns ? std::clamp<std::size_t>(4096 / columns, 1, 512) : 1;
}

std::size_t bulk_insert_limit(connection& db, table_metadata table)
{
    return bulk_insert_limit(db, table, bulk_output::keys);
}

result<prepared_statement> prepare_bulk_insert(connection& db, table_metadata table, std::size_t count)
{
    return prepare_bulk_insert(db, table, count, bulk_output::keys);
}

std::size_t bulk_insert_limit(connection&, table_metadata table, bulk_output output)
{
    const bool generated = table.columns[table.key_index].generated;
    const auto width = table.columns.size() - generated;
    if (!width || (generated && output == bulk_output::keys))
        return 1; // DEFAULT VALUES or one returned key per input
    return 65535 / width;
}

result<prepared_statement> prepare_bulk_insert(connection& db, table_metadata table, std::size_t count, bulk_output output)
{
    if (!count || count > bulk_insert_limit(db, table, output))
        return detail::failure("insert_many", "invalid row count or parameter limit");
    return db.prepare(insert_sql(table, count, output));
}

result<std::int64_t> execute_bulk_insert_without_keys(connection& db, bulk_count_request<parameter_list> request)
{
    if (!request.count || request.count > bulk_insert_limit(db, request.table, bulk_output::count))
        return detail::failure("insert_many", "invalid row count or parameter limit");
    return submit_bulk(request, [&](const parameter_list& params) {
        return db.execute(insert_sql(request.table, request.count, bulk_output::count), params);
    }).and_then(&result_buffer::affected_rows);
}

result<std::int64_t> execute_bulk_insert_without_keys(prepared_statement& stmt, bulk_count_request<parameter_list> request)
{
    return submit_bulk(request, [&](const parameter_list& params) {
        return stmt.execute(params);
    }).and_then(&result_buffer::affected_rows);
}

result<void> execute_bulk_insert(connection& db, bulk_insert_request<parameter_list, row_view> request)
{
    if (!request.count || request.count > bulk_insert_limit(db, request.table))
        return detail::failure("insert_many", "invalid row count or parameter limit");
    return run_bulk(request, [&](const parameter_list& params) {
        return db.execute(insert_sql(request.table, request.count), params);
    });
}

result<void> execute_bulk_insert(prepared_statement& stmt, bulk_insert_request<parameter_list, row_view> request)
{
    return run_bulk(request, [&](const parameter_list& params) { return stmt.execute(params); });
}

result<prepared_statement> prepare_crud(connection& db, table_metadata table, crud_operation kind)
{
    return db.prepare(crud_sql(table, kind));
}

result<void> execute_insert(connection& db, insert_request<parameter_list, row_view> request)
{
    return run(db, request);
}

result<void> execute_find(connection& db, find_request<parameter_list, row_view> request)
{
    return run(db, request);
}

result<void> execute_list(connection& db, list_request<row_view> request)
{
    return run(db, request);
}

result<std::int64_t> execute_update(connection& db, update_request<parameter_list> request)
{
    return run(db, request);
}

result<std::int64_t> execute_erase(connection& db, erase_request<parameter_list> request)
{
    return run(db, request);
}

result<void> execute_insert(prepared_statement& db, insert_request<parameter_list, row_view> request)
{
    return run(db, request);
}

result<void> execute_find(prepared_statement& db, find_request<parameter_list, row_view> request)
{
    return run(db, request);
}

result<void> execute_list(prepared_statement& db, list_request<row_view> request)
{
    return run(db, request);
}

result<std::int64_t> execute_update(prepared_statement& db, update_request<parameter_list> request)
{
    return run(db, request);
}

result<std::int64_t> execute_erase(prepared_statement& db, erase_request<parameter_list> request)
{
    return run(db, request);
}

} // namespace refql::postgres
