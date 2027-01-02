#ifndef REFQL_SQL_RELATIONSHIP_H
#define REFQL_SQL_RELATIONSHIP_H

#include <refql/operations.hpp>
#include "select.hpp"

namespace refql::sql {

template<class Order>
struct relationship_join
{
    ast::relationship_statement request;
    Order order;
    char prefix;
    std::size_t active;
    std::string_view schema;

    void project(builder& out) const
    {
        out.append(", parents.pos");
        const auto& q = request.query;
        if (!q.has_limit && !q.has_offset)
            return;
        out.append(", ROW_NUMBER() OVER (PARTITION BY parents.pos");
        // The window appears before WHERE, but parameters still follow
        // projection, predicate, order, paging in the public bind sequence.
        std::size_t slot = active + projection_slots(q);
        for (auto node : q.predicate)
            slot += node.operand_count;
        std::size_t ordered = 0;
        bool first = true;
        for (auto term : q.ordering) {
            out.append(first ? " ORDER BY " : ", ");
            first = false;
            if (term.related_count)
                append_related(out, q.ordered_counts[ordered++], q.sources, term.column.source_index, schema, prefix, slot);
            else
                append_column(out, q.sources, term.column);
            order(out, term);
        }
        out.append(")");
    }

    void join(builder& out) const
    {
        out.append(" JOIN parents ON parents.pos < ").parameter(prefix, active);
        std::size_t i = 0;
        for (auto column : request.match) {
            out.append(" AND ");
            append_column(out, request.query.sources, column);
            out.append(" = parents.k").number(i++);
        }
    }
};

// A fixed VALUES shape is reusable for the final partial group too. Only
// positions below the active count participate, even for duplicate keys.
inline result<std::string> relationship_sql(ast::relationship_statement request, std::string_view schema,
    char prefix, std::size_t maximum, auto aggregate, auto order, auto cast, sqlite_json_support support = {})
{
    auto q = request.query;
    auto invalid = [] { return refql::unexpected(error{-1, -1, "invalid relationship query", "include"}); };
    if (!request.capacity || request.match.empty() || !maximum
        || request.capacity > (maximum - 1) / request.match.size()
        || q.distinct || q.combination || !q.grouping.empty() || !q.windows.empty())
        return invalid();
    const auto active = request.capacity * request.match.size() + 1;
    if (auto ok = validate(q, maximum - active, -1, -1); !ok)
        return refql::unexpected(std::move(ok.error()));
    if (range_boundary(q.predicate)) return invalid();
    for (auto c : request.match)
        if (c.source_index >= q.sources.size() || c.field_index >= q.sources[c.source_index].table.columns.size())
            return invalid();
    for (auto term : q.projection)
        if (term.aggregate != aggregate_kind::none)
            return invalid();
    auto out = select_buffer(q, support);
    out.append("WITH parents(pos");
    for (std::size_t i = 0; i < request.match.size(); ++i)
        out.append(", k").number(i);
    out.append(") AS (VALUES ");
    std::size_t slot = 0;
    for (std::size_t i = 0; i < request.capacity; ++i) {
        out.append(i ? ", (" : "(").number(i);
        for (auto c : request.match) {
            out.append(", ").parameter(prefix, ++slot);
            cast(out, c.field_index);
        }
        out.append(")");
    }
    out.append(") ");
    const bool page = q.has_limit || q.has_offset;
    if (page) {
        // Explicit aliases avoid collisions with mapped names and joined fields.
        out.append(", ranked(");
        auto width = q.projection.empty() ? q.sources.front().table.columns.size() : q.projection.size();
        for (std::size_t i = 0; i < width; ++i)
            out.append("v").number(i).append(", ");
        out.append("pos, rn) AS (");
        q.ordering = {};
        q.ordered_counts = {};
    }
    slot = active;
    append_select(out, q, schema, prefix, slot, aggregate, order, nullptr, {},
                  relationship_join{request, order, prefix, active, schema});
    if (page) {
        for (const auto& test : request.query.ordered_counts)
            slot += test.parameters();
        out.append(") SELECT * FROM ranked WHERE ");
        const auto limit = slot + 1;
        const auto offset = limit + q.has_limit;
        if (q.has_offset)
            out.append("rn > ").parameter(prefix, offset);
        if (q.has_limit) {
            if (q.has_offset)
                out.append(" AND rn - ").parameter(prefix, offset);
            else
                out.append("rn");
            out.append(" <= ").parameter(prefix, limit);
        }
        out.append(" ORDER BY pos, rn");
    }
    return std::move(out).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_RELATIONSHIP_H
