#ifndef REFQL_INSPECTION_H
#define REFQL_INSPECTION_H

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <refql/error.hpp>
#include <refql/sql/ast/diagnostic.hpp>
#include <refql/reflection/entity.hpp>

namespace refql {

enum class relation_kind { table, view };

struct inspected_column
{
    std::string name;
    int position; // One-based order among exposed columns.
    std::optional<std::string> declared_type;
    std::optional<bool> nullable;
    std::optional<std::string> default_expression;
    bool generated;
    int primary_key_position; // Zero for non-key columns.
};

struct inspected_check
{
    std::optional<std::string> name;
    sql::ast::parse_result predicate;
    bool validated = true;
};

struct inspected_index_term
{
    std::optional<std::string> column; // Empty for an expression.
    std::optional<index_order> order;
    std::optional<bool> nulls_first;
    std::optional<sql::ast::parse_result> expression{};
};

struct inspected_index
{
    std::string name;
    bool unique;
    bool primary;
    bool partial;
    std::vector<inspected_index_term> terms;
    std::optional<sql::ast::parse_result> predicate{};
    bool supported = true;
};

struct inspected_foreign_key
{
    std::optional<std::string> name;
    std::string target_table;
    std::vector<std::string> columns;
    // SQLite permits an implicit reference to the parent's primary key.
    std::vector<std::optional<std::string>> target_columns;
    referential_action on_delete;
    referential_action on_update;
};

template<class DB>
[[nodiscard]] result<std::vector<std::string>> list_tables(DB& db)
{
    return execute_list_relations(db, relation_kind::table);
}

template<class DB>
[[nodiscard]] result<std::vector<std::string>> list_views(DB& db)
{
    return execute_list_relations(db, relation_kind::view);
}

namespace detail {

template<class DB>
result<std::optional<relation_kind>> relation(DB& db, std::string_view name)
{
    if (name.empty() || name.contains('\0'))
        return refql::unexpected(error{-1, -1, "invalid relation name", "inspect"});
    return execute_relation_kind(db, name);
}

template<class DB, class Read>
auto inspect_relation(DB& db, std::string_view name, Read read)
{
    using output = decltype(read());
    return relation(db, name).and_then([&](auto kind) -> output {
        if (!kind)
            return refql::unexpected(error{-1, -1, "missing table or view: " + std::string(name), "inspect"});
        return read();
    });
}

} // namespace detail

template<class DB>
[[nodiscard]] result<bool> table_exists(DB& db, std::string_view name)
{
    return detail::relation(db, name).transform([](auto kind) { return kind == relation_kind::table; });
}

template<class DB>
[[nodiscard]] result<bool> view_exists(DB& db, std::string_view name)
{
    return detail::relation(db, name).transform([](auto kind) { return kind == relation_kind::view; });
}

template<class DB>
[[nodiscard]] result<std::vector<inspected_column>> inspect_columns(DB& db, std::string_view name)
{
    return detail::inspect_relation(db, name, [&] { return execute_inspect_columns(db, name); });
}

template<class DB>
[[nodiscard]] result<std::vector<std::string>> inspect_primary_key(DB& db, std::string_view name)
{
    return inspect_columns(db, name).transform([](auto columns) {
        std::ranges::sort(columns, {}, &inspected_column::primary_key_position);
        std::vector<std::string> key;
        for (auto& column : columns)
            if (column.primary_key_position)
                key.push_back(std::move(column.name));
        return key;
    });
}

template<class DB>
[[nodiscard]] result<std::vector<inspected_check>> inspect_checks(DB& db, std::string_view name)
{
    return detail::inspect_relation(db, name, [&] { return execute_inspect_checks(db, name); });
}

template<reflected_record T, class DB>
[[nodiscard]] auto inspect_checks(DB& db) { return inspect_checks(db, sql_name_of<T>()); }

template<class DB>
[[nodiscard]] result<std::vector<inspected_index>> inspect_indexes(DB& db, std::string_view name)
{
    return detail::inspect_relation(db, name, [&] { return execute_inspect_indexes(db, name); });
}

template<class DB>
[[nodiscard]] result<std::vector<inspected_foreign_key>> inspect_foreign_keys(DB& db, std::string_view name)
{
    return detail::inspect_relation(db, name, [&] { return execute_inspect_foreign_keys(db, name); });
}

template<reflected_record T, class DB>
[[nodiscard]] auto table_exists(DB& db) { return table_exists(db, sql_name_of<T>()); }

template<reflected_record T, class DB>
[[nodiscard]] auto view_exists(DB& db) { return view_exists(db, sql_name_of<T>()); }

template<reflected_record T, class DB>
[[nodiscard]] auto inspect_columns(DB& db) { return inspect_columns(db, sql_name_of<T>()); }

template<reflected_record T, class DB>
[[nodiscard]] auto inspect_primary_key(DB& db) { return inspect_primary_key(db, sql_name_of<T>()); }

template<reflected_record T, class DB>
[[nodiscard]] auto inspect_indexes(DB& db) { return inspect_indexes(db, sql_name_of<T>()); }

template<reflected_record T, class DB>
[[nodiscard]] auto inspect_foreign_keys(DB& db) { return inspect_foreign_keys(db, sql_name_of<T>()); }

} // namespace refql

#endif // REFQL_INSPECTION_H
