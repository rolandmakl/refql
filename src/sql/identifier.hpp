#pragma once

#include <string>
#include <string_view>
#include <utility>

#include <refql/metadata.hpp>
#include "builder.hpp"

namespace refql::sql {

inline std::string quote_identifier(std::string_view name)
{
    builder sql(name.size() + 2);
    sql.identifier(name);
    return std::move(sql).finish();
}

inline std::string index_columns(table_metadata table, index_metadata index)
{
    builder text(32 * index.columns.size());
    text.append("(");
    bool first = true;
    for (auto position : index.columns) {
        if (!first)
            text.append(", ");
        text.identifier(table.columns[position].name);
        first = false;
    }
    text.append(")");
    return std::move(text).finish();
}

constexpr std::string_view action_sql(referential_action action)
{
    switch (action) {
    case referential_action::none:        return "NO ACTION";
    case referential_action::restrict:    return "RESTRICT";
    case referential_action::cascade:     return "CASCADE";
    case referential_action::set_null:    return "SET NULL";
    case referential_action::set_default: return "SET DEFAULT";
    }
    std::unreachable();
}

} // namespace refql::sql
