#include <refql/postgres/objects.hpp>
#include "identifier.hpp"
#include "state.hpp"

namespace refql::postgres {

result<std::string> qualified_name(const connection& db, const object_name& obj)
{
    if (!db.handle() || !detail::valid_identifier(obj.name)
        || (obj.schema && !detail::valid_identifier(*obj.schema)))
        return detail::failure("qualified_name", "closed connection or invalid identifier");
    auto prefix = obj.schema ? detail::quote_identifier(*obj.schema) + "." : std::string(db.schema_prefix());
    return prefix + detail::quote_identifier(obj.name);
}

namespace {

result<void> command(connection& db, std::string sql)
{
    auto done = db.execute(sql);
    if (!done)
        return refql::unexpected(std::move(done.error()));
    return {};
}

result<void> named_command(connection& db, std::string sql, std::string_view name, std::string suffix = {})
{
    if (!detail::valid_identifier(name))
        return detail::failure("command", "invalid identifier");
    return command(db, sql + detail::quote_identifier(name) + suffix);
}

result<void> relation_command(connection& db, std::string sql, const object_name& obj,
                              std::string suffix = {}, bool outside_transaction = false)
{
    auto name = qualified_name(db, obj);
    if (!name)
        return refql::unexpected(name.error());
    if (outside_transaction && db.transaction_status() != transaction_state::idle)
        return detail::failure("maintenance", "operation requires an idle connection");
    return command(db, sql + *name + suffix);
}

result<result_buffer> invoke(connection& db, const object_name& routine, const parameter_list& args, bool function)
{
    auto name = qualified_name(db, routine);
    if (!name)
        return refql::unexpected(name.error());
    sql::builder sql(48 + name->size() + args.size() * 6);
    sql.append(function ? "SELECT * FROM " : "CALL ").append(*name).append("(");
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i)
            sql.append(", ");
        sql.parameter('$', i + 1);
    }
    sql.append(")");
    return db.execute(std::move(sql).finish(), args);
}

} // namespace

result<void> create_schema(connection& db, std::string_view name) { return named_command(db, "CREATE SCHEMA ", name); }
result<void> drop_schema(connection& db, std::string_view name) { return named_command(db, "DROP SCHEMA ", name); }

result<result_buffer> call_procedure(connection& db, const object_name& name, const parameter_list& args)
{
    return invoke(db, name, args, false);
}

result<result_buffer> call_function(connection& db, const object_name& name, const parameter_list& args)
{
    return invoke(db, name, args, true);
}

namespace detail {
result<void> create_snapshot(connection& db, const object_name& obj, std::span<const std::string_view> columns,
                             std::string_view select_sql, bool with_data)
{
    if (select_sql.empty())
        return detail::failure("create_materialized_view", "empty SELECT");
    std::string suffix;
    for (auto column : columns) {
        if (!valid_identifier(column))
            return failure("create_materialized_view", "invalid column");
        suffix += suffix.empty() ? " (" : ", ";
        suffix += quote_identifier(column);
    }
    if (!columns.empty())
        suffix += ")";
    suffix += " AS ";
    suffix += select_sql;
    suffix += with_data ? " WITH DATA" : " WITH NO DATA";
    return relation_command(db, "CREATE MATERIALIZED VIEW ", obj, std::move(suffix));
}
} // namespace detail

result<void> create_materialized_view(connection& db, const object_name& obj, std::string_view select_sql,
                                      bool with_data)
{
    return detail::create_snapshot(db, obj, {}, select_sql, with_data);
}

result<void> refresh_materialized_view(connection& db, const object_name& obj, refresh_options options)
{
    if (options.concurrently && !options.with_data)
        return detail::failure("refresh_materialized_view", "concurrent refresh requires data");
    return relation_command(db, options.concurrently ? "REFRESH MATERIALIZED VIEW CONCURRENTLY "
                                                     : "REFRESH MATERIALIZED VIEW ",
                            obj, options.with_data ? " WITH DATA" : " WITH NO DATA");
}

result<void> drop_materialized_view(connection& db, const object_name& obj)
{
    return relation_command(db, "DROP MATERIALIZED VIEW ", obj);
}

result<std::vector<materialized_view_info>> materialized_views(connection& db)
{
    auto params = parameters(std::string(db.schema()));
    if (!params)
        return refql::unexpected(params.error());
    auto rows = db.execute("SELECT matviewname::text, ispopulated, hasindexes FROM pg_catalog.pg_matviews "
                           "WHERE schemaname::text = $1 ORDER BY matviewname", *params);
    if (!rows)
        return refql::unexpected(rows.error());
    std::vector<materialized_view_info> result;
    result.reserve(rows->row_count());
    for (int i = 0; i < rows->row_count(); ++i) {
        auto row = *rows->row(i);
        auto name = read_value<std::string>(row, 0);
        auto populated = read_value<bool>(row, 1);
        auto indexed = read_value<bool>(row, 2);
        if (!name || !populated || !indexed)
            return codec_error("invalid materialized view metadata");
        result.push_back({std::move(*name), *populated, *indexed});
    }
    return result;
}

result<void> vacuum(connection& db, const object_name& obj, vacuum_options options)
{
    std::string sql = "VACUUM ";
    if (options.full)
        sql += "FULL ";
    if (options.freeze)
        sql += "FREEZE ";
    if (options.analyze)
        sql += "ANALYZE ";
    return relation_command(db, std::move(sql), obj, {}, true);
}

result<void> analyze(connection& db, const object_name& obj)
{
    return relation_command(db, "ANALYZE ", obj);
}

result<void> reindex_table(connection& db, const object_name& obj, bool concurrently)
{
    return relation_command(db, concurrently ? "REINDEX TABLE CONCURRENTLY " : "REINDEX TABLE ", obj, {}, concurrently);
}

result<void> reindex_index(connection& db, const object_name& obj, bool concurrently)
{
    return relation_command(db, concurrently ? "REINDEX INDEX CONCURRENTLY " : "REINDEX INDEX ", obj, {}, concurrently);
}

result<std::vector<extension_info>> extensions(connection& db)
{
    auto rows = db.execute(R"(SELECT coalesce(a.name, e.extname)::text, e.extversion, a.default_version
        FROM pg_catalog.pg_available_extensions a FULL JOIN pg_catalog.pg_extension e ON e.extname = a.name
        ORDER BY 1)");
    if (!rows)
        return refql::unexpected(rows.error());
    std::vector<extension_info> result;
    result.reserve(rows->row_count());
    for (int i = 0; i < rows->row_count(); ++i) {
        auto row = *rows->row(i);
        auto name = read_value<std::string>(row, 0);
        auto installed = read_value<std::optional<std::string>>(row, 1);
        auto available = read_value<std::optional<std::string>>(row, 2);
        if (!name || !installed || !available)
            return codec_error("invalid extension metadata");
        result.push_back({std::move(*name), std::move(*installed), std::move(*available)});
    }
    return result;
}

result<void> create_extension(connection& db, std::string_view name, std::optional<std::string_view> schema)
{
    if (schema && !detail::valid_identifier(*schema))
        return detail::failure("create_extension", "invalid extension schema");
    return named_command(db, "CREATE EXTENSION ", name, schema ? " SCHEMA " + detail::quote_identifier(*schema) : "");
}

result<void> update_extension(connection& db, std::string_view name)
{
    return named_command(db, "ALTER EXTENSION ", name, " UPDATE");
}

result<void> drop_extension(connection& db, std::string_view name)
{
    return named_command(db, "DROP EXTENSION ", name);
}

} // namespace refql::postgres
