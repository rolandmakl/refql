#include <refql/sqlite/schema.hpp>

#include "identifier.hpp"

namespace refql::sqlite {

std::vector<std::string> detail::schema_statements(table_definition table)
{
    const auto name = table.name;
    const auto table_sql = detail::quote_identifier(name);
    std::vector<std::string> statements{"CREATE TABLE " + table_sql + " ("};
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        const auto& column = table.columns[i];
        const auto quoted = detail::quote_identifier(column.name);
        auto& sql = statements.front();
        if (i != 0)
            sql += ", ";
        sql += quoted + " ";
        sql += table.types[i];
        if (!column.nullable)
            sql += " NOT NULL";
        if (column.primary_key && table.key().size() == 1)
            sql += " PRIMARY KEY";
        if (column.unique)
            sql += " UNIQUE";
        if (const auto* fk = column.constraint()) {
            sql += " REFERENCES " + detail::quote_identifier(fk->table)
                   + " (" + detail::quote_identifier(fk->column) + ")";
            sql += " ON DELETE ";
            sql += detail::action_sql(fk->on_delete);
            sql += " ON UPDATE ";
            sql += detail::action_sql(fk->on_update);
        }
        if (column.indexed) {
            auto index = "refql_" + std::to_string(name.size()) + "_" + std::string(name)
                         + "_" + std::string(column.name);
            statements.push_back("CREATE INDEX " + detail::quote_identifier(index)
                                 + " ON " + table_sql + " (" + quoted + ")");
        }
    }
    refql::sql::append_constraints(statements.front(), table);
    statements.front() += ")";
    std::size_t ordinal = 0;
    for (auto index : table.composite_indexes) {
        auto index_name = "refql_multi_" + std::to_string(name.size()) + "_" + std::string(name)
                        + "_" + std::to_string(ordinal++);
        statements.push_back("CREATE INDEX " + detail::quote_identifier(index_name)
                             + " ON " + table_sql + " " + sql::index_columns(table, index));
    }
    return statements;
}

result<void> execute_create_table(connection& db, table_definition table)
{
    for (const auto& sql : detail::schema_statements(table)) {
        if (auto result = db.execute(sql); !result)
            return result;
    }
    return {};
}

} // namespace refql::sqlite
