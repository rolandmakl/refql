#pragma once

#include <string>
#include <string_view>
#include <utility>

#include <refql/metadata.hpp>

namespace refql::sqlite::detail {

inline std::string quote_identifier(std::string_view name)
{
    std::string sql = "\"";
    for (char c : name) {
        if (c == '"')
            sql += '"';
        sql += c;
    }
    sql += '"';
    return sql;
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

} // namespace refql::sqlite::detail
