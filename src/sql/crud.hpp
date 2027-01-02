#ifndef REFQL_SQL_CRUD_H
#define REFQL_SQL_CRUD_H

#include <refql/operations.hpp>
#include "builder.hpp"

#include "document.hpp"

namespace refql::sql {

inline void returning_key(builder& out, table_metadata table, bool qualify)
{
    bool first = true;
    for (auto i : table.key()) {
        out.append(first ? " RETURNING " : ", ");
        if (qualify)
            out.identifier(table.name).append(".");
        out.identifier(table.columns[i].name);
        first = false;
    }
}

inline std::string insert_record(const ast::record_statement& statement, std::string_view schema, char prefix)
{
    const auto& table = statement.table;
    const auto count = statement.count;
    const auto width = table.insert_width();
    builder out(80 + width * 20 + count * (2 + width * 6));
    out.append("INSERT INTO ").append(schema).identifier(table.name);
    if (!width) {
        out.append(" DEFAULT VALUES");
    } else {
        bool first = true;
        for (const auto& column : table.columns) {
            if (!column.insertable())
                continue;
            out.append(first ? " (" : ", ").identifier(column.name);
            first = false;
        }
        out.append(") VALUES ");
        std::size_t slot = 0;
        for (std::size_t row = 0; row < count; ++row) {
            out.append(row ? ", (" : "(");
            bool comma = false;
            for (const auto& column : table.columns) {
                if (!column.insertable()) continue;
                if (comma) out.append(", ");
                document_parameter(out, prefix, ++slot, column.document, true);
                comma = true;
            }
            out.append(")");
        }
    }
    if (statement.output == bulk_output::keys) returning_key(out, table, prefix == '?');
    return std::move(out).finish();
}

inline std::string select_record(const ast::record_statement& statement, std::string_view schema, char prefix)
{
    const auto& table = statement.table;
    const bool aliases = prefix == '?';
    builder out(80 + 32 * table.columns.size());
    out.append("SELECT ");
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        auto name = table.columns[i].name;
        if (i) out.append(", ");
        document_output(out, prefix, table.columns[i].document, [&] { out.append("t.").identifier(name); });
        if (aliases)
            out.append(" AS ").identifier(name);
    }
    out.append(" FROM ").append(schema).identifier(table.name).append(" AS t");
    if (statement.kind == crud_operation::find) {
        std::size_t slot = 0;
        for (auto i : table.key()) {
            out.append(slot ? " AND t." : " WHERE t.").identifier(table.columns[i].name).append(" = ");
            if (prefix == '?')
                out.append("?");
            else
                out.parameter(prefix, slot + 1);
            ++slot;
        }
    }
    return std::move(out).finish();
}

// Writer order for a record change is non-key columns followed by key
// parts. A delete has only the second range. SQLite qualifies key names.
inline std::string record_sql(const ast::record_statement& statement, std::string_view schema, char prefix)
{
    using enum crud_operation;
    switch (statement.kind) {
    case insert: return insert_record(statement, schema, prefix);
    case find: case list: return select_record(statement, schema, prefix);
    case update: case erase: break;
    default: return {};
    }
    const auto& table = statement.table;
    builder out(80 + 24 * table.columns.size());
    std::size_t slot = 0;
    auto parameter = [&](document_storage storage = document_storage::none) {
        out.append(" = ");
        document_parameter(out, prefix, ++slot, storage, true);
    };
    out.append(statement.kind == update ? "UPDATE " : "DELETE FROM ").append(schema).identifier(table.name);
    if (statement.kind == update) {
        for (const auto& column : table.columns) {
            if (!column.updatable()) continue;
            out.append(slot ? ", " : " SET ").identifier(column.name);
            parameter(column.document);
        }
    }
    bool first = true;
    for (auto index : table.key()) {
        out.append(first ? " WHERE " : " AND ");
        if (prefix == '?') out.append(schema).identifier(table.name).append(".");
        out.identifier(table.columns[index].name);
        parameter();
        first = false;
    }
    return std::move(out).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_CRUD_H
