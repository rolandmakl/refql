#pragma once

#include <algorithm>
#include <vector>

#include <refql/error.hpp>
#include <refql/query/description.hpp>
#include "identifier.hpp"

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

inline std::string alias(std::size_t source)
{
    return source == 0 ? "t" : "t" + std::to_string(source);
}

inline std::string qualified(std::span<const source_description> sources, column_ref column)
{
    auto& table = sources[column.source_index].table;
    return alias(column.source_index) + "." + quote_identifier(table.columns[column.field_index].name);
}

inline std::string_view comparison_sql(expression_op op)
{
    using enum expression_op;
    switch (op) {
    case equal:         return " = ";
    case not_equal:     return " <> ";
    case less:          return " < ";
    case less_equal:    return " <= ";
    case greater:       return " > ";
    case greater_equal: return " >= ";
    default:            return {};
    }
}

inline result<void> validate(select_description query, std::size_t max_slots, int invalid, int too_big)
{
    using enum expression_op;
    auto invalid_query = [invalid](const char* message) {
        return std::unexpected(error{invalid, invalid, message, "select"});
    };
    auto overflow = [too_big] {
        return std::unexpected(error{too_big, too_big, "too many parameters", "select"});
    };
    const auto sources = query.sources;
    if (sources.empty() || query.joins.size() != sources.size() - 1)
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
            || std::ranges::contains(query.grouping, term.column);
    };
    const bool aggregated = !query.projection.empty()
        && query.projection.front().aggregate != aggregate_kind::none;
    if (!grouped && aggregated && !query.ordering.empty())
        return invalid_query("ungrouped aggregates cannot order by a source field");
    for (auto field : query.projection) {
        if (!valid_expression(field, grouped)
            || (!grouped && (field.aggregate != aggregate_kind::none) != aggregated))
            return invalid_query("invalid projection or ungrouped bare field");
    }
    std::size_t next = 1;
    for (const auto& join : query.joins) {
        const auto fk = join.foreign_key;
        const auto key = join.target;
        if (!valid(fk) || !valid(key)
            || !((fk.source_index == next && key.source_index < next)
                || (key.source_index == next && fk.source_index < next)))
            return invalid_query("join must connect the next source to a previous source");

        const auto& reference = sources[fk.source_index].table.columns[fk.field_index].reference;
        const auto& parent = sources[key.source_index].table;
        if (!reference || reference->table != parent.name
            || reference->column != parent.columns[key.field_index].name)
            return invalid_query("join does not match the foreign key");

        if (join.kind != join_kind::inner && join.kind != join_kind::left)
            return invalid_query("unknown join kind");
        ++next;
    }
    const std::size_t paging = query.has_limit + query.has_offset;
    if (paging > max_slots)
        return overflow();
    max_slots -= paging;
    std::size_t slot = 0;
    auto predicate = [&](std::span<const expression_node> nodes, bool having) -> result<void> {
        std::size_t depth = 0;
        for (const auto& node : nodes) {
            const auto op = node.operation;
            const bool logical = op == logical_not || op == logical_and || op == logical_or;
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
            if (op == is_null || op == is_not_null || (op == in && !node.operand_count))
                continue;
            if (op != in && (comparison_sql(op).empty() || node.operand_count != 1))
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
    for (const auto& sort : query.ordering) {
        if ((!grouped && sort.aggregate != aggregate_kind::none)
            || !valid_expression(sort.expression(), grouped)
            || (sort.direction != sort_direction::ascending && sort.direction != sort_direction::descending))
            return invalid_query("invalid ordering expression");
    }
    return {};
}

// The validated postfix tree ends at its root. Index each subtree's first
// node so we can traverse left-to-right without recursion or copying SQL.
inline void append_predicate(std::string& sql, std::span<const expression_node> nodes,
                             std::size_t& slot, char prefix, auto expression)
{
    using enum expression_op;
    auto parameter = [&] {
        sql += prefix;
        sql += std::to_string(++slot);
    };
    auto leaf = [&](const expression_node& node) {
        const auto op = node.operation;
        if (op == in && node.operand_count == 0) {
            sql += "(1 = 0)";
            return;
        }
        sql += expression(node.expression());
        if (op == is_null || op == is_not_null) {
            sql += op == is_null ? " IS NULL" : " IS NOT NULL";
        } else if (op == in) {
            sql += " IN (";
            for (std::size_t i = 0; i < node.operand_count; ++i) {
                if (i)
                    sql += ", ";
                parameter();
            }
            sql += ')';
        } else {
            sql += comparison_sql(op);
            parameter();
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
            sql += ')';
            stack.pop_back();
        } else if (next == stage::right) {
            sql += op == logical_and ? " AND " : " OR ";
            next = stage::close;
            stack.push_back({i - 1});
        } else if (op == logical_not) {
            sql += "(NOT ";
            next = stage::close;
            stack.push_back({i - 1});
        } else if (op == logical_and || op == logical_or) {
            sql += '(';
            next = stage::right;
            stack.push_back({first[i - 1] - 1});
        } else {
            leaf(nodes[i]);
            stack.pop_back();
        }
    }
}

inline std::string projection(select_description query, auto expression)
{
    std::string fields;
    auto append = [&](projection_term term) {
        if (!fields.empty())
            fields += ", ";
        fields += expression(term);
        if (term.aggregate == aggregate_kind::none) {
            auto& table = query.sources[term.column.source_index].table;
            fields += " AS " + quote_identifier(table.columns[term.column.field_index].name);
        }
    };
    if (query.projection.empty()) {
        for (std::size_t i = 0; i < query.sources.front().table.columns.size(); ++i)
            append({{0, i}});
    } else {
        for (auto field : query.projection)
            append(field);
    }
    return fields;
}

inline std::string from(select_description query, auto target)
{
    auto sources = query.sources;
    std::string clause = " FROM " + target(sources.front().table) + " AS t";
    std::size_t next = 1;
    for (const auto& join : query.joins) {
        clause += join.kind == join_kind::inner ? " INNER JOIN " : " LEFT JOIN ";
        clause += target(sources[next].table) + " AS " + alias(next)
            + " ON " + qualified(sources, join.target) + " = " + qualified(sources, join.foreign_key);
        ++next;
    }
    return clause;
}

inline std::string group_by(select_description query)
{
    std::string clause;
    for (auto key : query.grouping) {
        clause += clause.empty() ? " GROUP BY " : ", ";
        clause += qualified(query.sources, key);
    }
    return clause;
}

} // namespace refql::sql
