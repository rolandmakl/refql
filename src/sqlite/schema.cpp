#include <refql/sqlite/schema.hpp>
#include <refql/sqlite/extensions.hpp>

#include "identifier.hpp"
#include "../sql/document.hpp"
#include "column_expression.hpp"
#include "../sql/schema_objects.hpp"

namespace refql::sqlite {

namespace detail {

static result<std::vector<std::string>> build_schema(table_definition table)
{
    const auto name = table.name;
    auto same = [](std::string_view a, std::string_view b) {
        return std::ranges::equal(a, b, {}, fold_ascii, fold_ascii);
    };
    for (auto& index : table.indexes) {
        if (same(index.name.substr(0, 7), "sqlite_") || same(index.name, name)
            || std::ranges::count_if(table.indexes, [&](auto& i) { return same(i.name, index.name); }) != 1)
            return unexpected(error{-1, -1, "reserved or conflicting SQLite index name", "create index"});
    }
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
        if (auto added = column_expressions.append(sql, table, i); !added)
            return unexpected(std::move(added.error()));
        if (column.document != document_storage::none)
            sql += " CHECK (" + sql::document_check(column) + ")";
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
    if (auto added = refql::sql::append_objects(column_expressions, table, statements.front(), statements, table_sql, false); !added)
        return unexpected(std::move(added.error()));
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

std::vector<std::string> schema_statements(table_definition table)
{
    auto built = build_schema(table);
    if (!built) throw std::invalid_argument(built.error().message);
    return std::move(*built);
}

} // namespace detail

result<void> execute_create_table(connection& db, table_definition table)
{
    if (std::ranges::any_of(table.columns, [](auto& c) { return c.document != document_storage::none; })) {
        auto available = features(db);
        if (!available) return unexpected(std::move(available.error()));
        bool binary = std::ranges::any_of(table.columns, [](auto& c) { return c.document == document_storage::binary; });
        if (!available->json || (binary && !available->jsonb))
            return unexpected(error{-1, -1, "SQLite lacks the requested JSON storage support", "create table"});
    }
    auto statements = detail::build_schema(table);
    if (!statements) return unexpected(std::move(statements.error()));
    for (const auto& sql : *statements) {
        auto outcome = db.execute(sql);
        if (!outcome) return unexpected(std::move(outcome.error()));
    }
    return {};
}

} // namespace refql::sqlite
