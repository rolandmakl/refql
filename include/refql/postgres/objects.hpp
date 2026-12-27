#ifndef REFQL_POSTGRES_OBJECTS_H
#define REFQL_POSTGRES_OBJECTS_H

#include <refql/postgres/codec.hpp>

namespace refql::postgres {

/// Each component is one identifier. An omitted schema uses the connection's schema.
struct object_name
{
    std::string name;
    std::optional<std::string> schema{};
};

[[nodiscard]] result<std::string> qualified_name(const connection&, const object_name&);
[[nodiscard]] result<void> create_schema(connection&, std::string_view);
[[nodiscard]] result<void> drop_schema(connection&, std::string_view);

[[nodiscard]] result<result_buffer> call_procedure(connection&, const object_name&, const parameter_list& = {});
[[nodiscard]] result<result_buffer> call_function(connection&, const object_name&, const parameter_list& = {});

template<bindable... T>
[[nodiscard]] result<parameter_list> parameters(const T&... values)
{
    parameter_list list;
    list.reserve(sizeof...(T));
    result<void> status;
    [[maybe_unused]] auto append = [&](const auto& value) {
        if (status)
            status = bind_value(list, static_cast<int>(list.size()) + 1, value);
    };
    (append(values), ...);
    if (!status)
        return refql::unexpected(status.error());
    return list;
}

template<bindable T, bindable... Args>
[[nodiscard]] result<T> call_scalar(connection& db, const object_name& function, const Args&... args)
{
    auto params = parameters(args...);
    if (!params)
        return refql::unexpected(params.error());
    auto rows = call_function(db, function, *params);
    if (!rows)
        return refql::unexpected(rows.error());
    if (rows->row_count() != 1 || rows->column_count() != 1)
        return codec_error("expected a single scalar result");
    return read_value<T>(*rows->row(0), 0);
}

struct refresh_options
{
    bool concurrently = false;
    bool with_data = true;
};

[[nodiscard]] result<void> create_materialized_view(connection&, const object_name&, std::string_view select_sql,
                                                     bool with_data = true);
[[nodiscard]] result<void> refresh_materialized_view(connection&, const object_name&, refresh_options = {});
[[nodiscard]] result<void> drop_materialized_view(connection&, const object_name&);
struct materialized_view_info
{
    std::string name;
    bool populated;
    bool has_indexes;
};
[[nodiscard]] result<std::vector<materialized_view_info>> materialized_views(connection&);

struct vacuum_options
{
    bool analyze = false;
    bool full = false;
    bool freeze = false;
};
[[nodiscard]] result<void> vacuum(connection&, const object_name&, vacuum_options = {});
[[nodiscard]] result<void> analyze(connection&, const object_name&);
[[nodiscard]] result<void> reindex_table(connection&, const object_name&, bool concurrently = false);
[[nodiscard]] result<void> reindex_index(connection&, const object_name&, bool concurrently = false);

struct extension_info
{
    std::string name;
    std::optional<std::string> installed_version;
    std::optional<std::string> default_version;
};
[[nodiscard]] result<std::vector<extension_info>> extensions(connection&);
[[nodiscard]] result<void> create_extension(connection&, std::string_view name,
                                             std::optional<std::string_view> schema = {});
[[nodiscard]] result<void> update_extension(connection&, std::string_view name);
[[nodiscard]] result<void> drop_extension(connection&, std::string_view name);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_OBJECTS_H
