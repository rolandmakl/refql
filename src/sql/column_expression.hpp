#ifndef REFQL_SQL_COLUMN_EXPRESSION_H
#define REFQL_SQL_COLUMN_EXPRESSION_H

#include <refql/schema.hpp>
#include "temporal_schema.hpp"
#include <refql/sql/ast/comparison.hpp>
#include <refql/sql/ast/statement.hpp>

namespace refql::sql {

// Use the engine parser and resolver for both DDL and inspection. Only
// application annotations reach the renderer, never text from the catalog.
template<class Definition>
struct column_rules
{
    ast::resolution_result (*resolve)(ast::tree_view, const Definition&, ast::resolution_options);
    result<std::string> (*render)(const ast::resolved_tree&, const ast::column_expression&);
    ast::parse_result (*parse)(std::string_view, ast::parse_options);

    bool (*equivalent_default)(ast::tree_view, ast::tree_view) = nullptr;
    std::optional<ast::parse_result> (*catalog_literals)(ast::tree_view) = nullptr;

    bool postgres = false;

    ast::resolution_result declared(ast::tree_view tree, const Definition& table, ast::resolution_options options) const
    {
        if (!std::ranges::any_of(tree.nodes(), [&](auto& n) {
                auto f = std::get_if<ast::function>(&n.value);
                return f && (calendar_function(tree.text(f->name)) || document_function(tree.text(f->name)) ||
                             tree.text(f->name) == "decimal_checked");
            })) return resolve(tree, table, options);
        builder sql(tree.source().size() + 64);
        append_schema_fragment(sql, tree, postgres, [&](auto& n) { sql.append(tree.source(n.source)); });
        auto native = parse(std::move(sql).finish(), {});
        if (!native) return unexpected(ast::semantic_error{ast::semantic_error_kind::unsupported_backend_feature,
                                                         {}, native.error().message});
        return resolve(*native, table, options);
    }

    result<std::string> expression(const Definition& table, const ast::column_expression& entry) const
    {
        const auto& column = table.columns[entry.index];
        const bool generated = column.write == column_write::generated;
        const auto context = generated ? ast::context::generated_column : ast::context::column_default;
        auto resolved = declared(entry.expression, table, {context, column.name});
        if (!resolved)
            return unexpected(error{-1, -1, resolved.error().message, "create table"});
        return render(*resolved, entry);
    }

    result<void> append(std::string& sql, const Definition& table, std::size_t index) const
    {
        auto policy = table.columns[index].write;
        if (policy != column_write::defaulted && policy != column_write::generated) return {};
        auto it = std::ranges::find(table.expressions, index, &ast::column_expression::index);
        if (it == table.expressions.end())
            return unexpected(error{-1, -1, "missing column expression", "create table"});
        auto value = expression(table, *it);
        if (!value) return unexpected(std::move(value.error()));
        if (policy == column_write::defaulted)
            sql += " DEFAULT (" + *value + ")";
        else {
            sql += " GENERATED ALWAYS AS (" + *value + ")";
            sql += it->storage == generation_storage::stored ? " STORED" : " VIRTUAL";
        }
        return {};
    }

    result<void> validate(auto& db, const Definition& table, validation_mode mode, schema_report& report) const
    {
        using issue = schema_issue_kind;
        if (std::ranges::any_of(table.expressions, [&](auto& entry) { return entry.index >= table.columns.size(); }))
            return unexpected(error{-1, -1, "invalid expression column", "validate table"});
        using context = ast::context;
        auto actual = inspect_expressions(db, table.name);
        if (!actual) return unexpected(std::move(actual.error()));
        const bool exact = mode == validation_mode::exact;
        for (auto& found : *actual) {
            auto field = std::ranges::find(table.columns, found.column, &column_metadata::name);
            if (field == table.columns.end()) continue;
            if (field->write == column_write::generated || field->write == column_write::defaulted) continue;
            if (found.context == context::generated_column)
                report.issues.push_back({issue::generation_mismatch, found.column, "ordinary", "generated"});
            else if (exact)
                report.issues.push_back({issue::unexpected_default, found.column, "absent", "DEFAULT"});
        }
        for (const auto& entry : table.expressions) {
            const auto& column = table.columns[entry.index];
            const bool generated = column.write == column_write::generated;
            const auto use = generated ? context::generated_column : context::column_default;
            auto found = std::ranges::find(*actual, column.name, &ast::schema_expression::column);
            auto add = [&](issue kind, std::string expected, std::string observed) {
                report.issues.push_back({kind, std::string(column.name), std::move(expected), std::move(observed)});
            };
            auto sql = expression(table, entry);
            if (!sql) {
                add(issue::unsupported_definition, std::string(entry.expression.source()), sql.error().message);
                continue;
            }
            if (found == actual->end() || found->context != use) {
                add(generated || found != actual->end() ? issue::generation_mismatch : issue::missing_default,
                    *sql, found == actual->end() ? "absent" : "different write policy");
                continue;
            }
            if (generated && exact && found->storage != entry.storage) {
                auto name = [](generation_storage s) { return s == generation_storage::stored ? "stored" : "virtual"; };
                add(issue::generation_storage_mismatch, name(entry.storage), name(found->storage));
            }
            auto expected = parse(*sql, {});
            auto& observed = found->expression;
            if (!expected || !observed) {
                add(issue::expression_indeterminate, *sql, "unsupported expression syntax");
                continue;
            }
            // Exact AST equality also covers backend clock adaptations whose
            // functions aren't part of the portable expression vocabulary.
            if (*expected == *observed) continue;
            if (!generated && equivalent_default && equivalent_default(*expected, *observed)) continue;
            auto left = resolve(*expected, table, {use, column.name});
            auto right = resolve(*observed, table, {use, column.name});
            auto text = std::string(observed->source());
            if (!left || !right) {
                add(issue::expression_indeterminate, *sql, text);
                continue;
            }
            auto comparison = ast::compare(*left, *right, {
                exact ? ast::comparison_mode::normalized : ast::comparison_mode::compatible, use});
            if (comparison.indeterminate()) add(issue::expression_indeterminate, *sql, text);
            else if (comparison.different()) add(generated ? issue::generation_mismatch : issue::default_mismatch, *sql, text);
        }
        return {};
    }
};

} // namespace refql::sql

#endif // REFQL_SQL_COLUMN_EXPRESSION_H
