#ifndef REFQL_SQL_COMBINATION_H
#define REFQL_SQL_COMBINATION_H

#include "contains.hpp"
#include "keyset.hpp"

namespace refql::sql {

// Bind complete branches from left to right. Numbered parameters allow a
// correlated condition to precede an outer HAVING, LIMIT or OFFSET in SQL.
inline std::size_t parameter_count(ast::select_statement d)
{
    if (d.combination) {
        auto total = parameter_count(d.combination->left) + parameter_count(d.combination->right);
        for (const auto& expr : d.combination->operands) total += expr.parameters();
        return total;
    }
    std::size_t n = d.has_limit + d.has_offset;
    n += projection_slots(d);
    for (const auto& key : d.key_expressions) n += key.parameters();
    for (const auto& test : d.ordered_counts) n += test.parameters();
    for (auto node : d.predicate)
        n += node.operand_count;
    for (auto node : d.having)
        n += node.operand_count;
    return n;
}

inline result<std::string> combination_sql(ast::select_statement root, std::string_view schema, char prefix,
                                           std::size_t maximum, auto aggregate, auto ordering,
                                           sqlite_json_support support = {})
{
    auto invalid = [](const char* reason) { return refql::unexpected(error{-1, -1, reason, "select"}); };
    // A user-supplied low-level view may even point back to itself. Check
    // both branches before counting parameters or entering a WITH chain.
    std::size_t remaining = 65535;
    auto bounded = [&](auto& self, const ast::select_statement& query, unsigned level) -> bool {
        if (!query.combination) return true;
        if (level >= 128 || !remaining) return false;
        --remaining;
        return self(self, query.combination->left, level + 1)
            && self(self, query.combination->right, level + 1);
    };
    if (!bounded(bounded, root, 0)) return invalid("compound query limit exceeded");
    std::vector<const void*> bindings;
    auto resolve = [&](ast::select_statement& query, std::vector<ast::source>& resolved) {
        if (!bindings.empty() && std::ranges::any_of(query.sources, &ast::source::cte)) {
            resolved.assign(query.sources.begin(), query.sources.end());
            for (auto& source : resolved) {
                if (!source.cte)
                    continue;
                auto it = std::ranges::find(bindings, source.cte);
                if (it == bindings.end())
                    return false;
                source.binding = it - bindings.begin();
            }
            query.sources = resolved;
        }
        return true;
    };
    auto render = [&](auto& self, ast::select_statement query, std::size_t start, std::size_t depth,
                      std::string condition) -> result<std::string> {
        using enum combination_kind;
        if (start > maximum)
            return invalid("too many parameters");
        if (!query.combination) {
            std::vector<ast::source> resolved;
            if (!resolve(query, resolved)) return invalid("unbound CTE source");
            if (auto status = validate(query, maximum - start, -1, -1); !status)
                return refql::unexpected(std::move(status.error()));
            // Nested pages use a single disjunction so a correlation applies
            // to every range before ordering and limiting the branch.
            std::size_t range_slots = 0;
            if (auto node = range_boundary(query.predicate)) {
                auto boundary = *node;
                range_slots = boundary.operand_count;
                boundary.operand_index += start;
                boundary.operand_index += projection_slots(query);
                builder ranges(128);
                ranges.scope = depth;
                bool first = true;
                for (auto range : keyset_ranges(query, boundary)) {
                    ranges.append(first ? "(" : " OR ");
                    append_range(ranges, query, boundary, range, prefix);
                    first = false;
                }
                ranges.append(")");
                if (!condition.empty())
                    ranges.append(" AND ").append(condition);
                condition = std::move(ranges).finish();
                query.predicate = ast::child(query.predicate, 0);
            }
            auto text = select_buffer(query, support);
            text.scope = depth;
            auto order = [&](builder& out, sort_term sort) { ordering(out, sort, query); };
            append_select(text, query, schema, prefix, start, aggregate, order, nullptr, condition);
            start += range_slots;
            if (query.has_limit)
                text.append(" LIMIT ").parameter(prefix, ++start);
            else if (query.has_offset && prefix == '?')
                text.append(" LIMIT -1");
            if (query.has_offset)
                text.append(" OFFSET ").parameter(prefix, ++start);
            return std::move(text).finish();
        }

        if (query.combination->kind == with) {
            const auto base = bindings.size();
            builder definitions(256);
            bool recursive = false;
            while (query.combination && query.combination->kind == with) {
                const auto& def = *query.combination;
                if (!def.cte || def.names.empty() || sql::contains(bindings, def.cte))
                    return invalid("invalid or duplicate CTE");
                if (bindings.size() != base)
                    definitions.append(", ");
                definitions.append("c").number(bindings.size()).append("(");
                bool first = true;
                for (auto name : def.names) {
                    if (!first)
                        definitions.append(", ");
                    definitions.identifier(name);
                    first = false;
                }
                definitions.append(") AS (");
                if (def.recursive) {
                    recursive = true;
                    auto parts = def.right.combination;
                    if (!parts || (parts->kind != union_all && parts->kind != union_distinct))
                        return invalid("expected recursive UNION");
                    auto anchor = self(self, parts->left, start, depth + 1, {});
                    if (!anchor)
                        return anchor;
                    definitions.append("SELECT * FROM (").append(*anchor).append(") AS seed");
                    definitions.append(parts->kind == union_all ? " UNION ALL " : " UNION ");
                    bindings.push_back(def.cte);
                    const auto& step = parts->right;
                    if (step.combination || !step.windows.empty() || !step.ordering.empty() || step.has_limit || step.has_offset
                        || !step.grouping.empty() || std::ranges::any_of(step.projection, [](auto term) {
                            return term.aggregate != aggregate_kind::none;
                        }))
                        return invalid("recursive step must be a plain SELECT");
                    auto next = self(self, step, start + parameter_count(parts->left), depth + 1, {});
                    if (!next)
                        return next;
                    definitions.append(*next);
                } else {
                    auto body = self(self, def.right, start, depth + 1, {});
                    if (!body)
                        return body;
                    definitions.append(*body);
                    bindings.push_back(def.cte);
                }
                definitions.append(") ");
                start += parameter_count(def.right);
                query = def.left;
            }
            auto body = self(self, query, start, depth, std::move(condition));
            bindings.resize(base);
            if (!body)
                return body;
            definitions.append(*body);
            return (recursive ? "WITH RECURSIVE " : "WITH ") + std::move(definitions).finish();
        }

        const auto& node = *query.combination;
        const auto kind = node.kind;
        const auto& left = node.left;
        const auto& right = node.right;
        const auto outer = node.outer;
        const auto inner = node.inner;
        if (kind == probe) {
            auto sub = self(self, left, start, depth + 1, {});
            if (!sub)
                return sub;
            return "SELECT EXISTS (" + *sub + ")";
        }
        const auto next = start + parameter_count(left);
        if (kind == exists || kind == not_exists || kind == in) {
            // Visit both branches before the correlation operands, even
            // though SQL places the outer expression before the subquery.
            auto slot = next + parameter_count(right);
            if (slot > maximum) return invalid("too many parameters");
            std::size_t operand = 0;
            auto field = [&](ast::select_statement d, column_ref col, std::size_t scope) -> result<std::string> {
                builder name(32, support);
                name.scope = scope;
                if (col.source_index == column_ref::computed) {
                    if (col.field_index != operand || operand >= node.operands.size())
                        return invalid("missing correlation expression");
                    const auto& expr = node.operands[operand++];
                    if (expr.scalar.empty()) return invalid("empty correlation expression");
                    std::vector<ast::source> resolved;
                    if (!resolve(d, resolved)) return invalid("unbound CTE source");
                    if (auto status = validate_scalar(expr, d.sources, expr.scalar.back().domain,
                                                      maximum - slot, -1, -1, d.joins); !status)
                        return refql::unexpected(std::move(status.error()));
                    append_scalar(name, expr.expression(), d.sources, schema, prefix, slot);
                } else {
                    if (col.source_index >= d.sources.size()
                        || col.field_index >= d.sources[col.source_index].table.columns.size())
                        return invalid("unknown correlation field");
                    append_column(name, d.sources, col);
                }
                return std::move(name).finish();
            };
            std::string link, predicate;
            if (kind == in) {
                auto lhs = field(left, outer, depth);
                if (!lhs) return lhs;
                predicate = *lhs + " IN (";
            } else {
                if (outer.source_index != column_ref::computed || !node.operands.empty()) {
                    auto lhs = field(left, outer, depth);
                    if (!lhs) return lhs;
                    auto rhs = field(right, inner, depth + 1);
                    if (!rhs) return rhs;
                    link = *rhs + " = " + *lhs;
                }
                predicate = kind == exists ? "EXISTS (" : "NOT EXISTS (";
            }
            if (operand != node.operands.size()) return invalid("unused correlation expression");
            auto sub = self(self, right, next, depth + 1, std::move(link));
            if (!sub)
                return sub;
            predicate += *sub + ")";
            if (!condition.empty())
                predicate += " AND " + condition;
            return self(self, left, start, depth, std::move(predicate));
        }

        if (!condition.empty())
            return invalid("apply correlations to the individual set branches");
        std::string_view op;
        switch (kind) {
        case union_all: op = " UNION ALL "; break;
        case union_distinct: op = " UNION "; break;
        case intersect: op = " INTERSECT "; break;
        case except: op = " EXCEPT "; break;
        default: return invalid("unknown set operation");
        }
        auto a = self(self, left, start, depth, {});
        if (!a)
            return a;
        auto b = self(self, right, next, depth, {});
        if (!b)
            return b;
        builder out(a->size() + b->size() + 80);
        out.append("SELECT * FROM (").append(*a).append(") AS lhs").append(op)
           .append("SELECT * FROM (").append(*b).append(") AS rhs");
        return std::move(out).finish();
    };
    return render(render, root, 0, 0, {});
}

} // namespace refql::sql

#endif // REFQL_SQL_COMBINATION_H
