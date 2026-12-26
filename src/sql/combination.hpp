#ifndef REFQL_SQL_COMBINATION_H
#define REFQL_SQL_COMBINATION_H

#include "keyset.hpp"

namespace refql::sql {

// Bind complete branches from left to right. Numbered parameters allow a
// correlated condition to precede an outer HAVING, LIMIT or OFFSET in SQL.
inline std::size_t parameter_count(select_description d)
{
    if (d.combination)
        return parameter_count(d.combination->left) + parameter_count(d.combination->right);
    std::size_t n = d.has_limit + d.has_offset;
    for (auto term : d.projection)
        n += term.arithmetic.parameter;
    for (auto node : d.predicate)
        n += node.operand_count;
    for (auto node : d.having)
        n += node.operand_count;
    return n;
}

inline result<std::string> combination_sql(select_description root, std::string_view schema, char prefix,
                                           std::size_t maximum, auto aggregate, auto ordering)
{
    auto invalid = [](const char* reason) { return std::unexpected(error{-1, -1, reason, "select"}); };
    auto render = [&](this auto& self, select_description query, std::size_t start, std::size_t depth,
                      std::string condition) -> result<std::string> {
        using enum combination_kind;
        if (start > maximum)
            return invalid("too many parameters");
        if (!query.combination) {
            if (auto status = validate(query, maximum - start, -1, -1); !status)
                return std::unexpected(std::move(status.error()));
            // Nested pages use a single disjunction so a correlation applies
            // to every range before ordering and limiting the branch.
            std::size_t range_slots = 0;
            if (auto node = range_boundary(query.predicate)) {
                auto boundary = *node;
                range_slots = boundary.operand_count;
                boundary.operand_index += start;
                for (auto term : query.projection)
                    boundary.operand_index += term.arithmetic.parameter;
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
                query.predicate = query.predicate.first(query.predicate.size() == 1 ? 0 : query.predicate.size() - 2);
            }
            auto text = select_buffer(query);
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

        const auto& [kind, left, right, outer, inner] = *query.combination;
        if (kind == probe) {
            auto sub = self(left, start, depth + 1, {});
            if (!sub)
                return sub;
            return "SELECT EXISTS (" + *sub + ")";
        }
        const auto next = start + parameter_count(left);
        if (kind == exists || kind == not_exists || kind == in) {
            auto field = [](select_description d, column_ref col, std::size_t scope) {
                builder name(32);
                name.scope = scope;
                append_column(name, d.sources, col);
                return std::move(name).finish();
            };
            auto valid = [](select_description d, column_ref col) {
                return col.source_index < d.sources.size()
                    && col.field_index < d.sources[col.source_index].table.columns.size();
            };
            std::string link, predicate;
            if (kind == in) {
                if (!valid(left, outer))
                    return invalid("unknown IN field");
                predicate = field(left, outer, depth) + " IN (";
            } else {
                if (outer.source_index != std::dynamic_extent) {
                    if (!valid(left, outer) || !valid(right, inner))
                        return invalid("unknown correlation field");
                    link = field(right, inner, depth + 1) + " = " + field(left, outer, depth);
                }
                predicate = kind == exists ? "EXISTS (" : "NOT EXISTS (";
            }
            auto sub = self(right, next, depth + 1, std::move(link));
            if (!sub)
                return sub;
            predicate += *sub + ")";
            if (!condition.empty())
                predicate += " AND " + condition;
            return self(left, start, depth, std::move(predicate));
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
        auto a = self(left, start, depth, {});
        if (!a)
            return a;
        auto b = self(right, next, depth, {});
        if (!b)
            return b;
        builder out(a->size() + b->size() + 80);
        out.append("SELECT * FROM (").append(*a).append(") AS lhs").append(op)
           .append("SELECT * FROM (").append(*b).append(") AS rhs");
        return std::move(out).finish();
    };
    return render(root, 0, 0, {});
}

} // namespace refql::sql

#endif // REFQL_SQL_COMBINATION_H
