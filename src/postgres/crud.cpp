#include <algorithm>

#include "select.hpp"
#include "../sql/find.hpp"
#include "../sql/crud.hpp"
#include "../sql/mutation.hpp"
#include "state.hpp"

namespace refql::postgres {
namespace {

std::string insert_sql(connection& db, table_metadata table, std::size_t count = 1, bulk_output output = bulk_output::keys)
{
    return sql::insert(table, db.schema_prefix(), count,
        [](sql::builder& out, std::size_t slot) { out.parameter('$', slot); },
        [&](sql::builder& out) {
            if (output == bulk_output::keys)
                sql::returning_key(out, table, false);
        });
}

std::string crud_sql(connection& db, table_metadata table, crud_operation kind)
{
    switch (kind) {
    case crud_operation::insert: return insert_sql(db, table);
    case crud_operation::find: return sql::select_record(table, db.schema_prefix(), false, "$1");
    case crud_operation::list: return sql::select_record(table, db.schema_prefix(), false, {});
    case crud_operation::update:
    case crud_operation::erase: break;
    default: return {};
    }
    sql::builder out(80 + 24 * table.columns.size());
    std::size_t slot = 0;
    if (kind == crud_operation::update) {
        out.append("UPDATE ").append(db.schema_prefix()).identifier(table.name);
        for (const auto& column : table.columns) {
            if (column.primary_key)
                continue;
            out.append(slot ? ", " : " SET ").identifier(column.name).append(" = ");
            out.parameter('$', ++slot);
        }
    } else {
        out.append("DELETE FROM ").append(db.schema_prefix()).identifier(table.name);
    }
    for (auto i : table.key()) {
        out.append(i == table.key_index ? " WHERE " : " AND ").identifier(table.columns[i].name).append(" = ");
        out.parameter('$', ++slot);
    }
    return std::move(out).finish();
}

result<result_buffer> submit(connection& db, table_metadata table, crud_operation kind,
                             const parameter_list& params)
{
    return db.execute(crud_sql(db, table, kind), params);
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
        return refql::unexpected(std::move(status.error()));
    return submit(target, table, kind, params);
}

result<void> run(auto& db, insert_request<parameter_list, row_view> request)
{
    auto rows = execute(db, request.table, crud_operation::insert, request.write);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    if (rows->row_count() != 1)
        return detail::failure("insert", "expected one returned key");
    return detail::read_all(*rows, request.read_key);
}

result<void> run(auto& db, find_request<parameter_list, row_view> request)
{
    auto rows = execute(db, request.table, crud_operation::find, request.write_key);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    if (rows->row_count() > 1)
        return detail::failure("find", "multiple rows for a single key");
    return detail::read_all(*rows, request.read);
}

result<void> run(auto& db, list_request<row_view> request)
{
    auto rows = submit(db, request.table, crud_operation::list, {});
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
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
        return refql::unexpected(std::move(status.error()));
    return submit_group(params);
}

result<void> run_bulk(bulk_insert_request<parameter_list, row_view> request, auto submit_group)
{
    auto rows = submit_bulk(request, submit_group);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read_key);
}

} // namespace

result<prepared_statement> prepare_mutation_handle(connection& db, mutation_description query)
{
    auto text = sql::mutation_sql(query, db.schema_prefix(), '$', 65535, -1, -1);
    if (!text)
        return refql::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<std::int64_t> execute_mutation(connection& db, mutation_request<parameter_list> request)
{
    auto text = sql::mutation_sql(request.query, db.schema_prefix(), '$', 65535, -1, -1);
    if (!text)
        return refql::unexpected(std::move(text.error()));
    parameter_list params;
    if (auto bound = request.write(params); !bound)
        return refql::unexpected(std::move(bound.error()));
    return db.execute(*text, params).and_then(&result_buffer::affected_rows);
}

result<std::int64_t> execute_mutation(prepared_statement& stmt, mutation_request<parameter_list> request)
{
    parameter_list params;
    params.reserve(stmt.parameter_count());
    if (auto bound = request.write(params); !bound)
        return refql::unexpected(std::move(bound.error()));
    return stmt.execute(params).and_then(&result_buffer::affected_rows);
}

result<void> execute_bulk_find(prepared_statement& stmt, bulk_find_request<parameter_list, row_view> request)
{
    return sql::read_matches(stmt, request);
}

change_limits bulk_change_limits(connection&, table_metadata table, crud_operation kind)
{
    const auto columns = kind == crud_operation::update ? table.columns.size() : table.key().size();
    if (!columns) return {};
    return {65535 / columns, std::clamp<std::size_t>(4096 / columns, 1, 512)};
}

namespace {

std::string lateral_find(connection& db, table_metadata table, std::size_t count, auto type)
{
    auto out = sql::begin_bulk_find(table, count, '$', type, 80 + table.columns.size() * 24);
    out.append("LATERAL (SELECT ");
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        if (i)
            out.append(", ");
        out.append("candidate.").identifier(table.columns[i].name);
    }
    out.append(" FROM ").append(db.schema_prefix()).identifier(table.name).append(" AS candidate WHERE ");
    sql::match_wanted(out, table, "candidate.");
    // A second match must reach the common decoder so it can reject a
    // non-unique key. LEFT JOIN still produces one NULL row for a miss.
    out.append(" LIMIT 2) AS t ON TRUE ORDER BY wanted.pos");
    return std::move(out).finish();
}

result<std::string> change_statement(connection& db, table_definition table, crud_operation kind,
                                     std::size_t count, detail::group_method method = detail::group_method::ordinary)
{
    if (table.key_index >= table.columns.size() || table.types.size() != table.columns.size())
        return detail::failure("prepare", "invalid bulk table definition");
    if (!count || count > bulk_change_limits(db, table, kind).maximum)
        return detail::failure("prepare", "invalid bulk count");
    if (kind == crud_operation::find) {
        auto type = [&](std::size_t i) { return detail::type_name(table.types[i]); };
        if (method == detail::group_method::lateral)
            return lateral_find(db, table, count, type);
        return sql::bulk_find(table, db.schema_prefix(), count, '$', type);
    }
    if (kind != crud_operation::update && kind != crud_operation::erase)
        return detail::failure("prepare", "invalid bulk change");
    if (count == 1)
        return crud_sql(db, table, kind);
    auto keys = table.key();
    auto key_names = [&](sql::builder& out) {
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i) out.append(", ");
            out.identifier(table.columns[keys[i]].name);
        }
    };
    auto key_list = [&](sql::builder& out, std::size_t stride) {
        if (keys.size() > 1) out.append("(");
        key_names(out);
        if (keys.size() > 1) out.append(")");
        out.append(" IN (");
        for (std::size_t row = 1; row <= count; ++row) {
            if (row > 1)
                out.append(", ");
            if (keys.size() > 1) out.append("(");
            for (std::size_t i = 0; i < keys.size(); ++i) {
                if (i) out.append(", ");
                out.parameter('$', row * stride - keys.size() + i + 1);
            }
            if (keys.size() > 1) out.append(")");
        }
        out.append(")");
    };
    if (kind == crud_operation::erase) {
        sql::builder out(80 + 8 * count);
        out.append("DELETE FROM ").append(db.schema_prefix()).identifier(table.name).append(" WHERE ");
        key_list(out, keys.size());
        return std::move(out).finish();
    }

    // VALUES has no target type context. Cast every placeholder explicitly,
    // in the non-key-then-key order of record_writer.
    const bool prefilter = method == detail::group_method::prefilter;
    sql::builder out(96 + table.columns.size() * (48 + 18 * count) + (prefilter ? 8 * count + 16 : 0));
    out.append("UPDATE ").append(db.schema_prefix()).identifier(table.name).append(" AS t SET ");
    bool first = true;
    for (const auto& column : table.columns) {
        if (column.primary_key)
            continue;
        if (!first)
            out.append(", ");
        out.identifier(column.name).append(" = v.").identifier(column.name);
        first = false;
    }
    out.append(" FROM (VALUES ");
    std::size_t slot = 0;
    auto parameter = [&](std::size_t i) {
        out.parameter('$', ++slot).append("::").append(detail::type_name(table.types[i]));
    };
    for (std::size_t row = 0; row < count; ++row) {
        out.append(row ? ", (" : "(");
        for (std::size_t i = 0; i < table.columns.size(); ++i) {
            if (table.columns[i].primary_key)
                continue;
            parameter(i);
            out.append(", ");
        }
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i) out.append(", ");
            parameter(keys[i]);
        }
        out.append(")");
    }
    out.append(") AS v(");
    for (const auto& column : table.columns)
        if (!column.primary_key)
            out.identifier(column.name).append(", ");
    key_names(out);
    for (auto i : keys) {
        auto key = table.columns[i].name;
        out.append(i == keys.front() ? ") WHERE t." : " AND t.").identifier(key).append(" = v.").identifier(key);
    }
    if (prefilter) {
        // Each VALUES row ends with its key. Reuse those slots to expose
        // an indexable restriction on the target without binding twice.
        out.append(" AND t.");
        key_list(out, table.columns.size());
    }
    return std::move(out).finish();
}

result<result_buffer> submit_group(direct_key_group& group, crud_operation kind,
                                   operation_callback<parameter_list> write)
{
    auto statement = change_statement(group.db, group.table, kind, group.count, group.method);
    if (!statement)
        return refql::unexpected(std::move(statement.error()));
    const auto slots = group.count * (kind == crud_operation::update ? group.table.columns.size() : group.table.key().size());
    parameter_list params;
    params.reserve(slots);
    if (auto status = write(params); !status)
        return refql::unexpected(std::move(status.error()));
    if (params.size() != slots)
        return detail::failure("bind", "wrong bulk parameter count");
    return group.db.execute(*statement, params);
}

} // namespace

result<prepared_statement> prepare_bulk_change(connection& db, table_definition table, crud_operation kind,
                                                std::size_t count)
{
    return change_statement(db, table, kind, count).and_then([&](const auto& text) { return db.prepare(text); });
}

result<prepared_statement> detail::prepare_lateral_find(connection& db, table_definition table, std::size_t count)
{
    return change_statement(db, table, crud_operation::find, count, group_method::lateral)
        .and_then([&](const auto& text) { return db.prepare(text); });
}

result<prepared_statement> detail::prepare_prefiltered_update(connection& db, table_definition table, std::size_t count)
{
    return change_statement(db, table, crud_operation::update, count, group_method::prefilter)
        .and_then([&](const auto& text) { return db.prepare(text); });
}

result<void> execute_bulk_find(direct_key_group& group, bulk_find_request<parameter_list, row_view> request)
{
    auto rows = submit_group(group, crud_operation::find, request.write);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    return sql::with_matches(request, [&](auto& read) { return detail::read_all(*rows, read); });
}

result<std::int64_t> execute_update(direct_key_group& group, update_request<parameter_list> request)
{
    return submit_group(group, crud_operation::update, request.write).and_then(&result_buffer::affected_rows);
}

result<std::int64_t> execute_erase(direct_key_group& group, erase_request<parameter_list> request)
{
    return submit_group(group, crud_operation::erase, request.write_key).and_then(&result_buffer::affected_rows);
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
    return db.prepare(insert_sql(db, table, count, output));
}

result<std::int64_t> execute_bulk_insert_without_keys(connection& db, bulk_count_request<parameter_list> request)
{
    if (!request.count || request.count > bulk_insert_limit(db, request.table, bulk_output::count))
        return detail::failure("insert_many", "invalid row count or parameter limit");
    return submit_bulk(request, [&](const parameter_list& params) {
        return db.execute(insert_sql(db, request.table, request.count, bulk_output::count), params);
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
        return db.execute(insert_sql(db, request.table, request.count), params);
    });
}

result<void> execute_bulk_insert(prepared_statement& stmt, bulk_insert_request<parameter_list, row_view> request)
{
    return run_bulk(request, [&](const parameter_list& params) { return stmt.execute(params); });
}

result<prepared_statement> prepare_crud(connection& db, table_metadata table, crud_operation kind)
{
    return db.prepare(crud_sql(db, table, kind));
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
