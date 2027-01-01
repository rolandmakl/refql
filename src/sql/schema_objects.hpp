#ifndef REFQL_SQL_SCHEMA_OBJECTS_H
#define REFQL_SQL_SCHEMA_OBJECTS_H

#include "column_expression.hpp"
#include "identifier.hpp"

namespace refql::sql {

template<class Definition>
result<void> append_objects(const column_rules<Definition>& rules, const Definition& table,
                            std::string& ddl, std::vector<std::string>& statements,
                            std::string_view target, bool postgres)
{
    using enum ast::context;
    auto render = [&](ast::tree_view tree, ast::context context) -> result<std::string> {
        auto resolved = rules.declared(tree, table, {context, {}});
        if (!resolved) return unexpected(error{-1, -1, resolved.error().message, "create table"});
        return rules.render(*resolved, {0, tree});
    };
    // Finish writing the table before appending statements. On SQLite ddl
    // references the first entry and vector growth may invalidate it.
    for (const auto& check : table.checks) {
        if (postgres && check.name.size() > 63)
            return unexpected(error{-1, -1, "CHECK name exceeds 63 bytes", "create table"});
        auto value = render(check.predicate, check_constraint);
        if (!value) return unexpected(std::move(value.error()));
        ddl += ", CONSTRAINT " + quote_identifier(check.name) + " CHECK (" + *value + ")";
    }
    for (const auto& index : table.indexes) {
        if (index.terms.empty() || (postgres && (index.name == table.name || index.name.size() > 63 || index.terms.size() > 32)))
            return unexpected(error{-1, -1, "invalid index name or key count", "create index"});
        std::string sql = index.unique ? "CREATE UNIQUE INDEX " : "CREATE INDEX ";
        sql += quote_identifier(index.name) + " ON " + std::string(target) + " (";
        bool first = true;
        for (auto& term : index.terms) {
            auto value = render(term.expression, index_expression);
            if (!value) return unexpected(std::move(value.error()));
            if (!first) sql += ", ";
            first = false;
            if (std::holds_alternative<ast::column>(term.expression.node(term.expression.root()).value))
                sql += *value;
            else
                sql += "(" + *value + ")";
            if (term.order != index_order::native) {
                bool desc = term.order == index_order::descending;
                sql += desc ? " DESC" : " ASC";
                if (postgres) sql += desc ? " NULLS LAST" : " NULLS FIRST";
            }
        }
        sql += ")";
        if (index.predicate.size()) {
            auto value = render(index.predicate, index_predicate);
            if (!value) return unexpected(std::move(value.error()));
            sql += " WHERE " + *value;
        }
        statements.push_back(std::move(sql));
    }
    return {};
}

} // namespace refql::sql

#endif // REFQL_SQL_SCHEMA_OBJECTS_H
