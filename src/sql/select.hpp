#ifndef REFQL_SQL_SELECT_H
#define REFQL_SQL_SELECT_H

#include <algorithm>
#include <bit>
#include <vector>

#include <refql/error.hpp>
#include <refql/query/description.hpp>
#include <refql/refql.hpp>
#include "contains.hpp"
#include "identifier.hpp"
#include "window.hpp"

// Private SQL helpers for the two compiled backends. Call validate before
// indexing any borrowed source or rendering the postfix expression stacks.
namespace refql::sql {

inline bool valid_projection(projection_term term)
{
    using enum aggregate_kind;
    switch (term.aggregate) {
    case count_rows:
        return term.input == aggregate_input::none && term.column == column_ref{};
    case none:
    case count:
    case count_distinct:
        return term.input == aggregate_input::none;
    case minimum:
    case maximum:
        return term.input >= aggregate_input::i8 && term.input <= aggregate_input::timestamp;
    case sum:
    case average:
        return term.input >= aggregate_input::i8 && term.input <= aggregate_input::real64;
    }
    return false;
}

inline void append_alias(builder& sql, std::size_t source)
{
    if (sql.scope)
        sql.append("q").number(sql.scope).append("_");
    sql.append("t");
    if (source)
        sql.number(source);
}

inline void append_column(builder& sql, std::span<const source_description> sources, column_ref column)
{
    append_alias(sql, column.source_index);
    sql.append(".").identifier(sources[column.source_index].table.columns[column.field_index].name);
}

inline std::string_view arithmetic_sql(arithmetic_op op)
{
    switch (op) {
    case arithmetic_op::add: return " + ";
    case arithmetic_op::subtract: return " - ";
    case arithmetic_op::multiply: return " * ";
    case arithmetic_op::divide: return " / ";
    default: return {};
    }
}

inline bool valid_calculation(calculation c, auto valid)
{
    return !arithmetic_sql(c.operation).empty() && c.domain >= aggregate_input::i8
        && c.domain <= aggregate_input::real64 && valid(c.left) && (c.parameter || valid(c.right));
}

inline void append_calculation(builder& out, std::span<const source_description> sources,
                               calculation c, char prefix, std::size_t& slot)
{
    if (c.parameter)
        ++slot;
    std::string_view bounds, type;
    auto right = [&] {
        if (c.parameter) {
            out.parameter(prefix, slot);
            // PostgreSQL may encounter a range check before the operation.
            // Keep binary parameter inference tied to the mapped column.
            if (!type.empty())
                out.append("::").append(type);
        } else
            append_column(out, sources, c.right);
    };

    if (prefix == '?') {
        // SQLite promotes overflowing integers to REAL and divides by zero
        // to NULL. Check the operands before coercion and the result before SET.
        auto domain = static_cast<std::size_t>(c.domain);
        out.append("refql_checked(refql_checked(");
        append_column(out, sources, c.left);
        out.append(",").number(domain).append(",0)").append(arithmetic_sql(c.operation));
        out.append("refql_checked(");
        right();
        out.append(",").number(domain).append(c.operation == arithmetic_op::divide ? ",1)," : ",0),");
        out.number(domain).append(",0)");
        return;
    }

    // PostgreSQL checks native integer overflow. Some C++ domains occupy
    // only part of the corresponding physical type, so guard those too.
    using enum aggregate_input;
    switch (c.domain) {
    case i8: bounds = " BETWEEN -128 AND 127"; type = "smallint"; break;
    case u8: bounds = " BETWEEN 0 AND 255"; type = "smallint"; break;
    case u16: bounds = " BETWEEN 0 AND 65535"; type = "integer"; break;
    case u32: bounds = " BETWEEN 0 AND 4294967295"; type = "bigint"; break;
    case u64: bounds = " >= 0"; type = "bigint"; break;
    case real32: bounds = " BETWEEN '-3.4028235e38' AND '3.4028235e38'"; type = "real"; break;
    case real64: bounds = " BETWEEN '-1.7976931348623157e308' AND '1.7976931348623157e308'"; type = "double precision"; break;
    default: break;
    }
    auto left = [&] { append_column(out, sources, c.left); };
    auto value = [&] {
        out.append("(");
        left();
        out.append(arithmetic_sql(c.operation));
        right();
        out.append(")");
    };
    if (bounds.empty())
        return value();
    out.append("(CASE WHEN NOT (");
    left();
    out.append(bounds).append(") OR NOT (");
    right();
    out.append(bounds).append(") OR NOT (");
    value();
    out.append(bounds).append(") THEN ('invalid arithmetic ' || COALESCE(");
    left();
    out.append("::text, 'NULL'))::").append(type).append(" ELSE ");
    value();
    out.append(" END)");
}

inline std::string_view comparison_sql(expression_op op)
{
    using enum expression_op;
    switch (op) {
    case like:          return " LIKE ";
    case equal:         return " = ";
    case not_equal:     return " <> ";
    case less:          return " < ";
    case less_equal:    return " <= ";
    case greater:       return " > ";
    case greater_equal: return " >= ";
    default:            return {};
    }
}

// A frozen keyset contributes the last conjunct, or the entire predicate.
inline const expression_node* range_boundary(std::span<const expression_node> nodes)
{
    if (nodes.size() == 1 && nodes.front().operation == expression_op::after_ranges)
        return &nodes.front();
    if (nodes.size() >= 3 && nodes.back().operation == expression_op::logical_and
        && nodes[nodes.size() - 2].operation == expression_op::after_ranges)
        return &nodes[nodes.size() - 2];
    return nullptr;
}

inline result<void> validate(select_description query, std::size_t max_slots, int invalid, int too_big)
{
    using enum expression_op;
    auto invalid_query = [invalid](const char* message) {
        return refql::unexpected(error{invalid, invalid, message, "select"});
    };
    auto overflow = [too_big] {
        return refql::unexpected(error{too_big, too_big, "too many parameters", "select"});
    };
    const auto sources = query.sources;
    for (auto source : sources)
        if (source.cte && source.binding == std::dynamic_extent)
            return invalid_query("unbound CTE source");
    if (sources.empty() || query.joins.size() < sources.size() - 1)
        return invalid_query("expected one join per additional source");
    const bool grouped = !query.grouping.empty();
    if ((!query.joins.empty() || grouped) && query.projection.empty())
        return invalid_query("joined or grouped SELECT requires a projection");
    if (!grouped && !query.having.empty())
        return invalid_query("HAVING requires grouping keys");
    auto valid = [&](column_ref column) {
        return column.source_index < sources.size()
            && column.field_index < sources[column.source_index].table.columns.size();
    };
    for (auto key : query.grouping) {
        if (!valid(key) || std::ranges::count(query.grouping, key) != 1)
            return invalid_query("unknown or duplicate grouping key");
    }
    auto valid_expression = [&](projection_term term, bool after_grouping) {
        if (!valid_projection(term))
            return false;
        if (term.aggregate != aggregate_kind::count_rows && !valid(term.column))
            return false;
        return !after_grouping || term.aggregate != aggregate_kind::none
            || sql::contains(query.grouping, term.column);
    };
    auto check_relation = [&](const relationship_condition& test, std::size_t source) -> result<void> {
        if (test.issue == relationship_issue::modifiers)
            return invalid_query("relationship predicates accept only filters");
        if (test.issue == relationship_issue::unsupported_operand)
            return invalid_query("unsupported relationship operand, provide relationship_operand by ADL");
        if (test.issue == relationship_issue::count_overflow)
            return invalid_query("relationship count threshold exceeds signed 64-bit range");
        if (source >= sources.size() || test.correlation.empty() || test.sources.empty()
            || test.test < relationship_test::exists || test.test > relationship_test::count
            || test.comparison > greater_equal
            || test.comparison < equal)
            return invalid_query("invalid relationship path or comparison");
        for (auto part : test.correlation) {
            const auto inner = part.inner;
            if (part.outer >= sources[source].table.columns.size() || inner.source_index >= test.sources.size()
                || inner.field_index >= test.sources[inner.source_index].table.columns.size())
                return invalid_query("invalid relationship correlation");
        }
        const projection_term count{{}, aggregate_kind::count_rows};
        select_description child{};
        child.sources = test.sources;
        child.joins = test.joins;
        child.predicate = test.predicate;
        child.relationships = test.nested;
        child.projection = {&count, 1};
        return validate(child, max_slots, invalid, too_big);
    };
    const bool aggregated = !query.projection.empty()
        && query.projection.front().window == window_kind::none
        && query.projection.front().aggregate != aggregate_kind::none;
    if (!grouped && aggregated && !query.ordering.empty())
        return invalid_query("ungrouped aggregates cannot order by a source field");
    std::size_t window = 0;
    std::size_t projected = 0;
    for (auto field : query.projection) {
        if (field.related_count) {
            if (grouped || aggregated || projected >= query.projected_counts.size()
                || field.window != window_kind::none || field.aggregate != aggregate_kind::none
                || field.arithmetic.operation != arithmetic_op::none)
                return invalid_query("invalid relationship count projection");
            const auto& test = query.projected_counts[projected++];
            if (test.test != relationship_test::count)
                return invalid_query("expected a count projection");
            if (auto status = check_relation(test, field.column.source_index); !status)
                return status;
            max_slots -= test.parameters();
            continue;
        }
        if (field.window != window_kind::none) {
            if (aggregated || window == query.windows.size() || !valid_projection(field)) REFQL_UNLIKELY
                return invalid_query("unexpected window expression");
            auto spec = query.windows[window++];
            if (!valid_window(field, spec, [&](column_ref c) { return valid_expression({c}, grouped); })) REFQL_UNLIKELY
                return invalid_query("invalid window expression");
            std::size_t count = has_argument(field.window) + has_offset(spec.first) + has_offset(spec.last);
            if (count > max_slots) REFQL_UNLIKELY
                return overflow();
            max_slots -= count;
            continue;
        }
        const auto calc = field.arithmetic;
        if (calc.operation != arithmetic_op::none) {
            if (field.aggregate != aggregate_kind::none || field.column != calc.left
                || !valid_calculation(calc, [&](column_ref c) { return valid_expression({c}, grouped); }))
                return invalid_query("invalid arithmetic projection");
            if (calc.parameter) {
                if (!max_slots)
                    return overflow();
                --max_slots;
            }
        }
        if (!valid_expression(field, grouped)
            || (!grouped && (field.aggregate != aggregate_kind::none) != aggregated))
            return invalid_query("invalid projection or ungrouped bare field");
    }
    if (projected != query.projected_counts.size())
        return invalid_query("unused count projection");
    if (window != query.windows.size())
        return invalid_query("unused window specification");
    std::size_t next = 0;
    join_kind kind{};
    for (const auto& join : query.joins) {
        if (join.continuation) {
            if (!next || kind != join.kind)
                return invalid_query("invalid join continuation");
        } else {
            kind = join.kind;
            ++next;
        }
        const auto fk = join.foreign_key;
        const auto key = join.target;
        if (!valid(fk) || !valid(key)
            || !((fk.source_index == next && key.source_index < next)
                || (key.source_index == next && fk.source_index < next)))
            return invalid_query("join must connect the next source to a previous source");

        if (join.kind != join_kind::inner && join.kind != join_kind::left)
            return invalid_query("unknown join kind");
        if (join.explicit_on) {
            if (comparison_sql(join.comparison).empty() || join.comparison == expression_op::like)
                return invalid_query("invalid join comparison");
            continue;
        }
        const auto& reference = sources[fk.source_index].table.columns[fk.field_index].reference;
        const auto& parent = sources[key.source_index].table;
        if (!reference || reference->table != parent.name
            || reference->column != parent.columns[key.field_index].name)
            return invalid_query("join does not match the foreign key");

    }
    if (next + 1 != sources.size())
        return invalid_query("incomplete joins");
    const std::size_t paging = query.has_limit + query.has_offset;
    if (paging > max_slots)
        return overflow();
    max_slots -= paging;
    std::size_t slot = 0;
    std::size_t related = 0;
    auto predicate = [&](std::span<const expression_node> nodes, bool having) -> result<void> {
        std::size_t depth = 0;
        for (const auto& node : nodes) {
            const auto op = node.operation;
            if (op == relationship) {
                if (having || node.column.field_index != related || related >= query.relationships.size()
                    || node.compares_fields() || node.aggregate != aggregate_kind::none)
                    return invalid_query("invalid relationship predicate");
                const auto& test = query.relationships[related++];
                if (auto status = check_relation(test, node.column.source_index); !status)
                    return status;
                if (node.operand_count != test.parameters() + (test.test == relationship_test::count)
                    || node.operand_index != (node.operand_count ? slot + 1 : 0))
                    return invalid_query("invalid relationship parameters");
                if (node.operand_count > max_slots - slot)
                    return overflow();
                slot += node.operand_count;
                ++depth;
                continue;
            }
            const bool logical = op == logical_not || op == logical_and || op == logical_or;
            if (node.compares_fields() && (comparison_sql(op).empty() || op == like || node.operand_count
                || node.operand_index || !valid_expression({node.other}, having)))
                return invalid_query("invalid field comparison");
            if (logical && (node.aggregate != aggregate_kind::none || node.input != aggregate_input::none))
                return invalid_query("logical operator cannot carry an aggregate");
            if ((logical || op == is_null || op == is_not_null || (op == in && !node.operand_count))
                && (node.operand_index || node.operand_count))
                return invalid_query("unexpected predicate parameter");
            if (logical) {
                if (depth < (op == logical_not ? 1u : 2u))
                    return invalid_query("missing logical operand");
                if (op != logical_not)
                    --depth;
                continue;
            }
            if ((!having && node.aggregate != aggregate_kind::none)
                || !valid_expression(node.expression(), having))
                return invalid_query("invalid predicate expression");
            ++depth;
            if (node.compares_fields() || op == is_null || op == is_not_null || (op == in && !node.operand_count))
                continue;
            if (op == after_ranges) {
                auto table = sources.front().table;
                if (having || grouped || sources.size() != 1 || query.has_offset
                    || &node != range_boundary(nodes)
                    || !refql::detail::indexed_order(table, query.ordering)
                    || std::size_t(std::bit_width(node.nulls)) > query.ordering.size()
                    || node.operand_count != query.ordering.size() - std::popcount(node.nulls))
                    return invalid_query("invalid indexed boundary");
                for (std::size_t i = 0; i < query.ordering.size(); ++i)
                    if ((node.nulls >> i & 1u) && !table.columns[query.ordering[i].column.field_index].nullable)
                        return invalid_query("NULL in required boundary field");
            } else if (op == after_order) {
                if (having || grouped || sources.size() != 1 || query.has_offset
                    || node.operand_count != query.ordering.size()
                    || !refql::detail::comparable_order(sources.front().table, query.ordering))
                    return invalid_query("invalid ordered boundary");
            } else if (op != in && (comparison_sql(op).empty() || node.operand_count != 1))
                return invalid_query("invalid comparison");
            if (node.operand_count > max_slots - slot)
                return overflow();
            if (node.operand_index != slot + 1)
                return invalid_query("invalid parameter index");
            slot += node.operand_count;
        }
        if (depth > 1)
            return invalid_query("uncombined predicates");
        return {};
    };
    if (auto status = predicate(query.predicate, false); !status)
        return status;
    if (auto status = predicate(query.having, true); !status)
        return status;
    if (related != query.relationships.size())
        return invalid_query("unused relationship predicate");
    std::size_t ordered = 0;
    max_slots -= slot;
    for (const auto& sort : query.ordering) {
        if (sort.related_count) {
            if (grouped || aggregated || query.distinct || ordered >= query.ordered_counts.size()
                || (sort.direction != sort_direction::ascending && sort.direction != sort_direction::descending))
                return invalid_query("invalid relationship count ordering");
            const auto& test = query.ordered_counts[ordered++];
            if (test.test != relationship_test::count)
                return invalid_query("expected count ordering");
            if (auto status = check_relation(test, sort.column.source_index); !status)
                return status;
            max_slots -= test.parameters();
            continue;
        }
        if (query.distinct && !query.projection.empty() && !sql::contains(query.projection, sort.expression()))
            return invalid_query("DISTINCT requires projected ordering expressions");
        if ((!grouped && sort.aggregate != aggregate_kind::none)
            || !valid_expression(sort.expression(), grouped)
            || (sort.direction != sort_direction::ascending && sort.direction != sort_direction::descending))
            return invalid_query("invalid ordering expression");
    }
    if (ordered != query.ordered_counts.size())
        return invalid_query("unused count ordering");
    return {};
}

inline void append_sources(builder& sql, std::span<const source_description> sources,
                           std::span<const join_term> joins, std::string_view schema)
{
    auto relation = [&](source_description source) {
        if (source.cte)
            sql.append("c").number(source.binding);
        else
            sql.append(schema).identifier(source.table.name);
        sql.append(" AS ");
    };
    sql.append(" FROM ");
    relation(sources.front());
    append_alias(sql, 0);
    std::size_t next = 1;
    for (const auto& join : joins) {
        if (join.continuation) {
            sql.append(" AND ");
        } else {
            sql.append(join.kind == join_kind::inner ? " INNER JOIN " : " LEFT JOIN ");
            relation(sources[next]);
            append_alias(sql, next++);
            sql.append(" ON ");
        }
        append_column(sql, sources, join.target);
        sql.append(join.explicit_on ? comparison_sql(join.comparison) : " = ");
        append_column(sql, sources, join.foreign_key);
    }
}

inline void append_related(builder&, const relationship_condition&, std::span<const source_description>,
                           std::size_t, std::string_view, char, std::size_t&);

// The validated postfix tree ends at its root. Index each subtree's first
// node so we can traverse left-to-right without recursion or copying SQL.
inline void append_predicate(builder& sql, std::span<const expression_node> nodes,
                             std::size_t& slot, char prefix, auto expression,
                             std::span<const sort_term> ordering = {},
                             std::span<const source_description> sources = {},
                             std::span<const relationship_condition> relationships = {},
                             std::string_view schema = {})
{
    using enum expression_op;
    auto parameter = [&] {
        sql.parameter(prefix, ++slot);
    };
    auto leaf = [&](const expression_node& node) {
        const auto op = node.operation;
        if (op == relationship) {
            const auto& test = relationships[node.column.field_index];
            append_related(sql, test, sources, node.column.source_index, schema, prefix, slot);
            if (test.test == relationship_test::count) {
                sql.append(comparison_sql(test.comparison));
                parameter();
            }
            return;
        }
        if (op == after_order) {
            sql.append("(");
            for (std::size_t i = 0; i < ordering.size(); ++i) {
                if (i)
                    sql.append(", ");
                expression(ordering[i].expression());
            }
            sql.append(ordering.front().direction == sort_direction::ascending ? ") > (" : ") < (");
            for (std::size_t i = 0; i < ordering.size(); ++i) {
                if (i)
                    sql.append(", ");
                parameter();
            }
            sql.append(")");
            return;
        }
        if (op == in && node.operand_count == 0) {
            sql.append("(1 = 0)");
            return;
        }
        expression(node.expression());
        if (op == is_null || op == is_not_null) {
            sql.append(op == is_null ? " IS NULL" : " IS NOT NULL");
        } else if (op == in) {
            sql.append(" IN (");
            for (std::size_t i = 0; i < node.operand_count; ++i) {
                if (i)
                    sql.append(", ");
                parameter();
            }
            sql.append(")");
        } else {
            sql.append(comparison_sql(op));
            if (node.compares_fields())
                expression(projection_term{node.other});
            else
                parameter();
            if (op == like)
                sql.append(" ESCAPE '!'");
        }
    };
    if (nodes.empty())
        return;
    if (nodes.size() == 1)
        return leaf(nodes.front());

    std::vector<std::size_t> first;
    first.reserve(nodes.size());
    for (auto& node : nodes) {
        const auto op = node.operation;
        const auto start = op == logical_not ? first.back()
            : op == logical_and || op == logical_or ? first[first.back() - 1] : first.size();
        first.push_back(start);
    }

    enum class stage { enter, right, close };
    struct frame { std::size_t index; stage next = stage::enter; };
    std::vector<frame> stack;
    stack.reserve(nodes.size());
    stack.push_back({nodes.size() - 1});
    while (!stack.empty()) {
        auto& [i, next] = stack.back();
        const auto op = nodes[i].operation;
        if (next == stage::close) {
            sql.append(")");
            stack.pop_back();
        } else if (next == stage::right) {
            sql.append(op == logical_and ? " AND " : " OR ");
            next = stage::close;
            stack.push_back({i - 1});
        } else if (op == logical_not) {
            sql.append("(NOT ");
            next = stage::close;
            stack.push_back({i - 1});
        } else if (op == logical_and || op == logical_or) {
            sql.append("(");
            next = stage::right;
            stack.push_back({first[i - 1] - 1});
        } else {
            leaf(nodes[i]);
            stack.pop_back();
        }
    }
}

// Each nested SELECT introduces a fresh alias scope. Only the correlation
// terms refer to the enclosing scope, even for recursive self relationships.
inline void append_related(builder& sql, const relationship_condition& relation,
                           std::span<const source_description> outer, std::size_t source,
                           std::string_view schema, char prefix, std::size_t& slot)
{
    if (relation.test == relationship_test::missing)
        sql.append("NOT ");
    sql.append(relation.test == relationship_test::count ? "(SELECT COUNT(*)" : "EXISTS (SELECT 1");
    ++sql.scope;
    append_sources(sql, relation.sources, relation.joins, schema);
    bool first = true;
    for (auto part : relation.correlation) {
        sql.append(first ? " WHERE " : " AND ");
        first = false;
        append_column(sql, relation.sources, part.inner);
        sql.append(" = ");
        --sql.scope;
        append_column(sql, outer, {source, part.outer});
        ++sql.scope;
    }
    if (!relation.predicate.empty()) {
        sql.append(" AND (");
        append_predicate(sql, relation.predicate, slot, prefix, [&](projection_term term) {
            append_column(sql, relation.sources, term.column);
        }, {}, relation.sources, relation.nested, schema);
        sql.append(")");
    }
    --sql.scope;
    sql.append(")");
}

// Hints depend on the statement shape, never on a row limit or an operand value.
inline std::size_t predicate_size(std::span<const expression_node> nodes)
{
    std::size_t size = 0;
    for (auto node : nodes)
        size += 16 + 7 * node.operand_count;
    return size;
}

inline builder select_buffer(select_description query)
{
    auto width = query.projection.empty() ? query.sources.front().table.columns.size() : query.projection.size();
    return builder(96 + width * 32 + query.joins.size() * 64
                   + predicate_size(query.predicate) + predicate_size(query.having));
}

template<class Extension = std::nullptr_t>
inline void append_select(builder& sql, select_description query, std::string_view schema,
                          char prefix, std::size_t& slot, auto aggregate, auto ordering,
                          void (*append_guard)(builder&, const select_description&) = nullptr,
                          std::string_view extra_condition = {}, Extension extension = nullptr)
{
    auto sources = query.sources;
    std::size_t window = 0;
    auto column = [&](column_ref c) { append_column(sql, sources, c); };
    auto expression = [&](projection_term term) {
        std::string_view suffix;
        if (term.window != window_kind::none && term.window != window_kind::aggregate) {
            append_window_function(sql, term, prefix, slot, column);
            if (term.window == window_kind::ntile && prefix == '$')
                suffix = "::bigint";
        } else if (term.arithmetic.operation != arithmetic_op::none)
            append_calculation(sql, sources, term.arithmetic, prefix, slot);
        else if (term.aggregate == aggregate_kind::none)
            append_column(sql, sources, term.column);
        else if (term.aggregate == aggregate_kind::count_rows)
            sql.append("COUNT(*)");
        else
            suffix = aggregate(sql, sources, term);
        if (term.window != window_kind::none)
            append_over(sql, query.windows[window++], prefix, slot, column, ordering);
        sql.append(suffix);
    };
    sql.append(query.distinct ? "SELECT DISTINCT " : "SELECT ");
    bool first = true;
    std::size_t projected = 0;
    auto project = [&](projection_term term) {
        if (!first)
            sql.append(", ");
        first = false;
        if (term.related_count) {
            append_related(sql, query.projected_counts[projected++], sources, term.column.source_index, schema, prefix, slot);
            return;
        }
        expression(term);
        if (term.aggregate == aggregate_kind::none && term.window == window_kind::none) {
            auto& table = sources[term.column.source_index].table;
            sql.append(" AS ").identifier(table.columns[term.column.field_index].name);
        }
    };
    if (query.projection.empty()) {
        for (std::size_t i = 0; i < sources.front().table.columns.size(); ++i)
            project({{0, i}});
    } else {
        for (auto field : query.projection)
            project(field);
    }
    if constexpr (!std::is_same_v<Extension, std::nullptr_t>)
        extension.project(sql);
    append_sources(sql, sources, query.joins, schema);
    if constexpr (!std::is_same_v<Extension, std::nullptr_t>)
        extension.join(sql);
    if (!query.predicate.empty()) {
        sql.append(" WHERE ");
        append_predicate(sql, query.predicate, slot, prefix, expression, query.ordering, sources, query.relationships, schema);
        if (append_guard && projection_slots(query) == 0)
            append_guard(sql, query);
    }
    if (!extra_condition.empty())
        sql.append(query.predicate.empty() ? " WHERE " : " AND ").append(extra_condition);
    first = true;
    for (auto key : query.grouping) {
        sql.append(first ? " GROUP BY " : ", ");
        first = false;
        append_column(sql, sources, key);
    }
    if (!query.having.empty()) {
        sql.append(" HAVING ");
        append_predicate(sql, query.having, slot, prefix, expression);
    }
    first = true;
    std::size_t ordered = 0;
    for (const auto& sort : query.ordering) {
        sql.append(first ? " ORDER BY " : ", ");
        first = false;
        if (sort.related_count)
            append_related(sql, query.ordered_counts[ordered++], sources, sort.column.source_index, schema, prefix, slot);
        else
            expression(sort.expression());
        ordering(sql, sort);
    }
}

inline result<void> create_view(auto& db, std::string_view schema, std::string_view name,
                                std::span<const std::string_view> columns, select_description query,
                                auto aggregate, auto ordering)
{
    // A stored definition has no parameter slots, including LIMIT/OFFSET.
    if (auto status = validate(query, 0, -1, -1); !status)
        return status;
    if (columns.empty() || columns.size() != query.projection.size())
        return refql::unexpected(error{-1, -1, "view projection width mismatch", "create_view"});
    auto text = select_buffer(query);
    text.append("CREATE VIEW ").append(schema).identifier(name).append(" (");
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i)
            text.append(", ");
        text.identifier(columns[i]);
    }
    text.append(") AS ");
    std::size_t slot = 0;
    append_select(text, query, schema, '?', slot, aggregate, ordering);
    auto created = db.execute(std::move(text).finish());
    if (!created)
        return refql::unexpected(std::move(created.error()));
    return {};
}

} // namespace refql::sql

#endif // REFQL_SQL_SELECT_H
