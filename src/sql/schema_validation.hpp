#ifndef REFQL_SQL_SCHEMA_VALIDATION_H
#define REFQL_SQL_SCHEMA_VALIDATION_H

#include "column_expression.hpp"
#include "indexes.hpp"
#include "document.hpp"

namespace refql::sql {

// Consume named objects first. Only ordinary keys may participate in
// whole-table uniqueness and legacy column/index matching.
template<class Definition>
result<std::vector<index_column>> compare_objects(auto& db, const column_rules<Definition>& rules,
    const Definition& table, validation_mode mode, schema_report& report, bool postgres)
{
    using issue = schema_issue_kind;
    using enum ast::context;
    const bool exact = mode == validation_mode::exact;
    auto add = [&](issue kind, std::string_view name, std::string_view expected, std::string_view actual) {
        report.issues.push_back({kind, std::string(name), std::string(expected), std::string(actual)});
    };
    auto compare = [&](std::string_view name, ast::tree_view expected, const ast::parse_result& actual,
                       ast::context context, issue mismatch) {
        if (!actual) {
            add(issue::expression_indeterminate, name, expected.source(), actual.error().message);
            return;
        }
        auto left = rules.declared(expected, table, {context, {}});
        auto right = rules.resolve(*actual, table, {context, {}});
        if (!left || !right) {
            add(issue::expression_indeterminate, name, expected.source(), actual->source());
            return;
        }
        ast::comparison_options options{
            exact ? ast::comparison_mode::normalized : ast::comparison_mode::compatible, context};
        auto result = ast::compare(*left, *right, options);
        if (result.different() && rules.catalog_literals) {
            auto spelling = rules.catalog_literals(expected);
            if (spelling && *spelling) {
                auto catalog = rules.resolve(**spelling, table, {context, {}});
                if (catalog) result = ast::compare(*catalog, *right, options);
            }
        }
        if (result.indeterminate()) add(issue::expression_indeterminate, name, expected.source(), actual->source());
        else if (result.different()) add(mismatch, name, expected.source(), actual->source());
    };

    auto checks = execute_inspect_checks(db, table.name);
    if (!checks) return unexpected(std::move(checks.error()));
    for (auto& expected : table.checks) {
        auto check = std::ranges::find_if(*checks, [&](auto& c) { return c.name == expected.name; });
        if (check == checks->end()) {
            add(issue::missing_check, expected.name, expected.predicate.source(), "absent");
            continue;
        }
        if (!check->validated) add(issue::check_mismatch, expected.name, "validated", "NOT VALID");
        compare(expected.name, expected.predicate, check->predicate, check_constraint, issue::check_mismatch);
        checks->erase(check);
    }
    if (!postgres) {
        for (auto& column : table.columns) {
            if (column.document == document_storage::none) continue;
            auto constraint = document_check(column);
            auto expected = rules.parse(constraint, {});
            if (!expected) return unexpected(error{-1, -1, expected.error().message, "JSON check"});
            auto found = std::ranges::find_if(*checks, [&](auto& candidate) {
                return candidate.predicate && ast::compare(*expected, *candidate.predicate).equivalent();
            });
            if (found != checks->end()) checks->erase(found);
            else add(issue::missing_check, column.name, constraint, "absent");
        }
    }
    for (auto& check : *checks)
        add(check.predicate ? issue::unexpected_check : issue::expression_indeterminate,
            check.name.value_or(""), "absent", check.predicate ? check.predicate->source() : check.predicate.error().message);

    auto indexes = execute_inspect_indexes(db, table.name);
    if (!indexes) return unexpected(std::move(indexes.error()));
    std::vector<index_column> ordinary;
    for (auto& index : *indexes) {
        auto match = std::ranges::find(table.indexes, index.name, &ast::index_definition::name);
        if (match == table.indexes.end() || index.primary) {
            bool simple = !index.partial && std::ranges::all_of(index.terms, [](auto& t) { return t.column.has_value(); });
            if (!simple) {
                auto known = [&](const auto& expression, ast::context context) {
                    if (!expression || !*expression) return false;
                    auto resolved = rules.resolve(**expression, table, {context, {}});
                    return resolved && resolved->complete();
                };
                if (!index.supported)
                    add(issue::unsupported_definition, index.name, "ordinary B-tree", index.name);
                else if ((index.partial && !known(index.predicate, index_predicate))
                         || std::ranges::any_of(index.terms, [&](auto& t) {
                                return !t.column && !known(t.expression, index_expression);
                            }))
                    add(issue::expression_indeterminate, index.name, "supported expression", index.name);
                else if (exact || index.unique)
                    add(issue::unexpected_index, index.name, "absent", index.name);
                continue;
            }
            for (auto& term : index.terms)
                ordinary.push_back({index.name, term.column.value_or(""), index.primary, index.unique,
                    index.supported, term.order == index_order::descending, term.nulls_first.value_or(false)});
            continue;
        }
        auto name = match->name;
        if (!index.supported)
            add(issue::unsupported_definition, name, "ordinary B-tree", "unsupported index options");
        if (match->unique != index.unique)
            add(issue::index_uniqueness_mismatch, name, match->unique ? "unique" : "ordinary",
                index.unique ? "unique" : "ordinary");
        if (bool(match->predicate.size()) != index.partial)
            add(issue::index_predicate_mismatch, name, match->predicate.size() ? "partial" : "full",
                index.partial ? "partial" : "full");
        else if (index.partial) {
            if (index.predicate)
                compare(name, match->predicate, *index.predicate, index_predicate, issue::index_predicate_mismatch);
            else add(issue::expression_indeterminate, name, match->predicate.source(), "unknown predicate");
        }
        if (match->terms.size() != index.terms.size()) {
            add(issue::index_expression_mismatch, name, std::to_string(match->terms.size()), std::to_string(index.terms.size()));
            continue;
        }
        for (std::size_t i = 0; i < match->terms.size(); ++i) {
            auto [tree, order] = match->terms[i];
            auto& term = index.terms[i];
            bool desc = order == index_order::descending;
            if (term.order != (desc ? index_order::descending : index_order::ascending)
                || (postgres && term.nulls_first != (order == index_order::ascending)))
                add(issue::index_order_mismatch, name, tree.source(), "different direction or NULL ordering");
            if (term.column) {
                if (quote_identifier(*term.column) != tree.source())
                    add(issue::index_expression_mismatch, name, tree.source(), *term.column);
            } else if (term.expression)
                compare(name, tree, *term.expression, index_expression, issue::index_expression_mismatch);
            else add(issue::expression_indeterminate, name, tree.source(), "unknown expression");
        }
    }
    for (auto& index : table.indexes)
        if (!std::ranges::any_of(*indexes, [&](auto& i) { return !i.primary && index.name == i.name; }))
            add(issue::missing_index, index.name, "present", "absent");
    return ordinary;
}

} // namespace refql::sql

#endif // REFQL_SQL_SCHEMA_VALIDATION_H
