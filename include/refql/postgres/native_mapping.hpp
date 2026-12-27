#ifndef REFQL_POSTGRES_NATIVE_MAPPING_H
#define REFQL_POSTGRES_NATIVE_MAPPING_H

#include <refql/postgres/schema.hpp>
#include <refql/postgres/explain.hpp>
#include <refql/postgres/objects.hpp>
#include <refql/postgres/copy.hpp>
#include <refql/query/combination.hpp>

namespace refql::postgres {

namespace detail {

result<std::string> select_statement(select_description, parameter_list&, std::string_view);

template<refql::detail::read_query Q>
result<std::string> explain_read(connection& db, const Q& query, explain_options options, bool analyze)
{
    return refql::detail::describe_read(db, query, [&](select_description description) -> result<std::string> {
        parameter_list params;
        auto sql = select_statement(description, params, db.schema_prefix());
        if (!sql)
            return refql::unexpected(sql.error());
        refql::detail::read_bindings<Q> bindings{query};
        auto write = refql::detail::query_writer(bindings, "explain");
        if (auto bound = write(params); !bound)
            return refql::unexpected(bound.error());
        return analyze ? explain_analyze(db, *sql, options, params) : explain(db, *sql, options, params);
    });
}

} // namespace detail

template<refql::detail::read_query Q>
[[nodiscard]] result<std::string> explain(connection& db, const Q& query, explain_options options = {})
{
    return detail::explain_read(db, query, options, false);
}

template<refql::detail::read_query Q>
[[nodiscard]] result<std::string> explain_analyze(connection& db, const Q& query, explain_options options = {})
{
    return detail::explain_read(db, query, options, true);
}

template<mappable_record T, bindable... Args>
[[nodiscard]] result<std::vector<T>> call_rows(connection& db, const object_name& function, const Args&... args)
{
    auto params = parameters(args...);
    if (!params)
        return refql::unexpected(params.error());
    auto rows = call_function(db, function, *params);
    if (!rows)
        return refql::unexpected(rows.error());
    refql::detail::record_decoder<T> decoder;
    std::vector<T> output;
    output.reserve(rows->row_count());
    for (int i = 0; i < rows->row_count(); ++i) {
        auto record = decoder.decode(*rows->row(i));
        if (!record)
            return refql::unexpected(record.error());
        output.push_back(std::move(*record));
    }
    return output;
}

namespace detail {
result<void> create_snapshot(connection&, const object_name&, std::span<const std::string_view>,
                             std::string_view, bool);
}

template<refql::detail::read_query Q>
[[nodiscard]] result<void> create_materialized_view(connection& db, const object_name& name,
                                                     const Q& query, bool with_data = true)
{
    return refql::detail::describe_read(db, query, [&](select_description description) -> result<void> {
        parameter_list params;
        auto sql = detail::select_statement(description, params, db.schema_prefix());
        if (!sql)
            return refql::unexpected(sql.error());
        refql::detail::read_bindings<Q> bindings{query};
        auto write = refql::detail::query_writer(bindings, "create_materialized_view");
        if (auto bound = write(params); !bound)
            return bound;
        if (params.size())
            return refql::unexpected(error{-1, -1, "materialized view requires a parameter-free query",
                                         "create_materialized_view"});
        using projection = refql::detail::output_of_t<Q>;
        std::span<const std::string_view> columns;
        if constexpr (requires { projection::output_names; })
            columns = projection::output_names;
        return detail::create_snapshot(db, name, columns, *sql, with_data);
    });
}

template<refql::detail::read_query Q> requires view_entity<typename Q::row_type>
[[nodiscard]] result<void> create_materialized_view(connection& db, const Q& query, bool with_data = true)
{
    return create_materialized_view(db, {std::string(entity_descriptor<typename Q::row_type>::table_name)},
                                    query, with_data);
}

template<view_entity T>
[[nodiscard]] result<void> refresh_materialized_view(connection& db, refresh_options options = {})
{
    return refresh_materialized_view(db, {std::string(entity_descriptor<T>::table_name)}, options);
}

template<view_entity T>
[[nodiscard]] result<void> drop_materialized_view(connection& db)
{
    return drop_materialized_view(db, {std::string(entity_descriptor<T>::table_name)});
}

template<table_entity T>
[[nodiscard]] result<void> analyze(connection& db)
{
    return analyze(db, {std::string(entity_descriptor<T>::table_name)});
}

template<table_entity T>
[[nodiscard]] result<void> vacuum(connection& db, vacuum_options options = {})
{
    return vacuum(db, {std::string(entity_descriptor<T>::table_name)}, options);
}

template<table_entity T>
[[nodiscard]] result<void> reindex_table(connection& db, bool concurrently = false)
{
    return reindex_table(db, {std::string(entity_descriptor<T>::table_name)}, concurrently);
}

template<table_entity T>
[[nodiscard]] result<std::int64_t> copy_from(connection& db, const copy_source& source, copy_options options = {})
{
    return copy_from(db, {std::string(entity_descriptor<T>::table_name)}, source, std::move(options));
}

template<table_entity T>
[[nodiscard]] result<std::int64_t> copy_to(connection& db, const copy_sink& sink, copy_options options = {})
{
    return copy_to(db, {std::string(entity_descriptor<T>::table_name)}, sink, std::move(options));
}

} // namespace refql::postgres

#endif // REFQL_POSTGRES_NATIVE_MAPPING_H
