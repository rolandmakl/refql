#ifndef REFQL_SQL_CRUD_H
#define REFQL_SQL_CRUD_H

#include <refql/operations.hpp>
#include "builder.hpp"

namespace refql::sql {

inline std::string insert(table_metadata table, std::string_view schema, std::size_t count,
                          auto parameter, auto returning)
{
    const auto width = table.columns.size() - table.columns[table.key_index].generated;
    builder out(80 + width * 20 + count * (2 + width * 6));
    out.append("INSERT INTO ").append(schema).identifier(table.name);
    if (!width) {
        out.append(" DEFAULT VALUES");
    } else {
        bool first = true;
        for (const auto& column : table.columns) {
            if (column.generated)
                continue;
            out.append(first ? " (" : ", ").identifier(column.name);
            first = false;
        }
        out.append(") VALUES ");
        std::size_t slot = 0;
        for (std::size_t row = 0; row < count; ++row) {
            out.append(row ? ", (" : "(");
            for (std::size_t i = 0; i < width; ++i) {
                if (i)
                    out.append(", ");
                parameter(out, ++slot);
            }
            out.append(")");
        }
    }
    returning(out);
    return std::move(out).finish();
}

inline std::string select_record(table_metadata table, std::string_view schema,
                                 bool aliases, std::string_view key_parameter)
{
    builder out(80 + 32 * table.columns.size());
    out.append("SELECT ");
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        auto name = table.columns[i].name;
        out.append(i ? ", t." : "t.").identifier(name);
        if (aliases)
            out.append(" AS ").identifier(name);
    }
    out.append(" FROM ").append(schema).identifier(table.name).append(" AS t");
    if (!key_parameter.empty())
        out.append(" WHERE t.").identifier(table.columns[table.key_index].name).append(" = ").append(key_parameter);
    return std::move(out).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_CRUD_H
