#ifndef REFQL_SQL_KEYSET_H
#define REFQL_SQL_KEYSET_H

#include "contains.hpp"
#include "select.hpp"

namespace refql::sql {

// Each range fixes an equal prefix, then differs strictly at one field.
// NULLs after a descending value form a separate, disjoint range.
struct keyset_range
{
    std::size_t pivot;
    bool null_tail;
};

inline std::vector<keyset_range> keyset_ranges(select_description query, const expression_node& boundary)
{
    std::vector<keyset_range> ranges;
    ranges.reserve(query.ordering.size() * 2);
    for (auto i = query.ordering.size(); i-- > 0;) {
        auto sort = query.ordering[i];
        const bool desc = sort.direction == sort_direction::descending;
        if (desc && (boundary.nulls >> i & 1u))
            continue;
        ranges.push_back({i, false});
        if (desc && query.sources.front().table.columns[sort.column.field_index].nullable)
            ranges.push_back({i, true});
    }
    return ranges;
}

inline void append_range(builder& out, select_description query, const expression_node& boundary,
                         keyset_range range, char prefix)
{
    auto slot = boundary.operand_index;
    for (std::size_t i = 0; i <= range.pivot; ++i) {
        if (i)
            out.append(" AND ");
        auto sort = query.ordering[i];
        append_column(out, query.sources, sort.column);
        const bool pivot = i == range.pivot;
        if (pivot && range.null_tail)
            out.append(" IS NULL");
        else if (boundary.nulls >> i & 1u)
            out.append(pivot ? " IS NOT NULL" : " IS NULL");
        else {
            const bool asc = sort.direction == sort_direction::ascending;
            out.append(!pivot ? " = " : asc ? " > " : " < ").parameter(prefix, slot++);
        }
    }
}

enum class range_plan { filter, flat_union, limited_union };

// One statement, one set of numbered parameters. SQLite merges a flat
// compound SELECT. PostgreSQL also bounds the work inside each branch.
inline std::string range_statement(select_description query, expression_node boundary,
                                   std::string_view schema, char prefix, auto aggregate, auto ordering,
                                   range_plan plan, std::size_t max_branches = 0)
{
    boundary.operand_index += projection_slots(query);
    const bool calculated = !query.projected_counts.empty() || !query.windows.empty() || std::ranges::any_of(query.projection,
        [](auto term) { return term.arithmetic.operation != arithmetic_op::none; });
    const auto ranges = keyset_ranges(query, boundary);
    const bool split = !calculated && !query.distinct && query.has_limit && ranges.size() > 1 && plan != range_plan::filter
        && (!max_branches || ranges.size() <= max_branches);
    const bool limited = split && plan == range_plan::limited_union;
    const auto table = query.sources.front().table;
    auto arm = query;
    arm.predicate = query.predicate.first(query.predicate.size() == 1 ? 0 : query.predicate.size() - 2);
    arm.ordering = {};
    // Compound ORDER BY needs visible columns. Keep one copy of each
    // inside, then restore the requested output (including duplicates).
    std::vector<projection_term> fields;
    bool wrap = false;
    if (split && !query.projection.empty()) {
        auto add = [&](projection_term term) {
            if (!sql::contains(fields, term))
                fields.push_back(term);
        };
        for (auto term : query.projection)
            add(term);
        for (auto sort : query.ordering)
            add(sort.expression());
        wrap = !std::ranges::equal(fields, query.projection);
        arm.projection = fields;
    }

    auto base = select_buffer(arm);
    std::size_t slot = 0;
    append_select(base, arm, schema, prefix, slot, aggregate, ordering);
    base.append(arm.predicate.empty() ? " WHERE " : " AND ");
    auto head = std::move(base).finish();
    builder out((head.size() + 96) * (split ? ranges.size() : 1));
    auto order = [&] {
        bool first = true;
        for (auto sort : query.ordering) {
            out.append(first ? " ORDER BY " : ", ");
            if (calculated)
                append_column(out, query.sources, sort.column);
            else
                out.identifier(table.columns[sort.column.field_index].name);
            ordering(out, sort);
            first = false;
        }
    };
    auto limit = [&] {
        if (query.has_limit)
            out.append(" LIMIT ").parameter(prefix, boundary.operand_index + boundary.operand_count);
    };
    if (wrap) {
        out.append("SELECT ");
        bool first = true;
        for (auto term : query.projection) {
            if (!first)
                out.append(", ");
            out.identifier(table.columns[term.column.field_index].name);
            first = false;
        }
        out.append(" FROM (");
    }
    if (!split)
        out.append(head).append("(");
    bool first = true;
    for (auto range : ranges) {
        if (!first)
            out.append(split ? " UNION ALL " : " OR ");
        first = false;
        if (limited)
            out.append("(");
        if (split)
            out.append(head);
        append_range(out, query, boundary, range, prefix);
        if (limited) {
            order();
            limit();
            out.append(")");
        }
    }
    if (!split)
        out.append(")");
    order();
    limit();
    if (wrap) {
        out.append(") AS page");
        order();
    }
    return std::move(out).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_KEYSET_H
