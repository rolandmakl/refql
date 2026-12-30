#ifndef REFQL_SQL_VALUE_H
#define REFQL_SQL_VALUE_H

#include <vector>
#include <refql/query/description.hpp>
#include "builder.hpp"

namespace refql::sql {

// Native signed widths rely on PostgreSQL's own overflow checks.
struct arithmetic_domain
{
    std::string_view type;
    std::string_view bounds{};
};

inline arithmetic_domain postgres_domain(aggregate_input domain)
{
    using enum aggregate_input;
    switch (domain) {
    case i8: return {"smallint", " BETWEEN -128 AND 127"};
    case text: return {"text"};
    case boolean: return {"boolean"};
    case i16: return {"smallint"};
    case i32: return {"integer"};
    case i64: return {"bigint"};
    case u8: return {"smallint", " BETWEEN 0 AND 255"};
    case u16: return {"integer", " BETWEEN 0 AND 65535"};
    case u32: return {"bigint", " BETWEEN 0 AND 4294967295"};
    case u64: return {"bigint", " >= 0"};
    case real32: return {"real", " BETWEEN '-3.4028235e38' AND '3.4028235e38'"};
    case real64: return {"double precision", " BETWEEN '-1.7976931348623157e308' AND '1.7976931348623157e308'"};
    default: return {};
    }
}

// Shared by the SQLite function registry and both arithmetic renderers.
// Each name fixes the domain and whether a non-NULL zero is an error.
inline constexpr const char* sqlite_check_name(aggregate_input domain, bool divisor = false)
{
    using enum aggregate_input;
    switch (domain) {
    case i8:     return divisor ? "refql_divisor_i8" : "refql_i8";
    case u8:     return divisor ? "refql_divisor_u8" : "refql_u8";
    case i16:    return divisor ? "refql_divisor_i16" : "refql_i16";
    case u16:    return divisor ? "refql_divisor_u16" : "refql_u16";
    case i32:    return divisor ? "refql_divisor_i32" : "refql_i32";
    case u32:    return divisor ? "refql_divisor_u32" : "refql_u32";
    case i64:    return divisor ? "refql_divisor_i64" : "refql_i64";
    case u64:    return divisor ? "refql_divisor_u64" : "refql_u64";
    case real32: return divisor ? "refql_divisor_f32" : "refql_f32";
    case real64: return divisor ? "refql_divisor_f64" : "refql_f64";
    case boolean: return "refql_bool";
    case text: return "refql_text";
    case timestamp: return "refql_i64";
    default: return nullptr;
    }
}

inline std::size_t arity(value_node node)
{
    using enum value_operation;
    switch (node.operation) {
    case field: case parameter: case predicate: case reduction: case group_key: case related_count: return 0;
    case negate: case convert: case lower: case upper: case length: case trim:
    case absolute: case floor: case ceil: case is_null: case is_not_null: case logical_not:
        return 1;
    case conditional: case coalesce: case substring: case concat: return node.arguments;
    case replace: return 3;
    default: return 2;
    }
}

inline bool valid_arguments(value_node node, std::span<const aggregate_input> args)
{
    using enum value_operation;
    using enum aggregate_input;
    const auto type = node.domain;
    const auto numeric = [](auto d) { return d >= i8 && d <= real64; };
    const auto same = [&] {
        for (auto arg : args)
            if (arg != type) return false;
        return true;
    };
    if (node.arguments && node.arguments != args.size()) return false;
    switch (node.operation) {
    case related_count: return type == i64;
    case reduction: return type == timestamp || numeric(type) || type == text;
    case field: case parameter: case group_key: return numeric(type) || type == text || type == boolean;
    case predicate: return type == boolean;
    case negate:
        return same() && numeric(type) && type != u8 && type != u16 && type != u32 && type != u64;
    case modulo: return same() && type >= i8 && type <= u64;
    case absolute: case add: case subtract: case multiply: case divide: return same() && numeric(type);
    case convert: return numeric(type) && numeric(args[0]);
    case coalesce: case concat: return args.size() >= 2 && same() && (node.operation != concat || type == text);
    case nullif: return same();
    case conditional:
        if (args.size() < 2) return false;
        for (std::size_t i = 0; i < args.size(); ++i)
            if (args[i] != (i % 2 == 0 && i + 1 < args.size() ? boolean : type)) return false;
        return true;
    case lower: case upper: case trim: case replace: return same() && type == text;
    case length: return args[0] == text && type == i64;
    case substring:
        return (args.size() == 2 || args.size() == 3) && type == text && args[0] == text
            && args[1] == i32 && (args.size() == 2 || args[2] == i32);
    case round: return (type == real32 || type == real64) && args[0] == type && args[1] == i32;
    case floor: case ceil: return (type == real32 || type == real64) && same();
    case equal: case not_equal: case less: case less_equal: case greater: case greater_equal:
        return type == boolean && args[0] == args[1];
    case is_null: case is_not_null: return type == boolean;
    case logical_not: case logical_and: case logical_or: return type == boolean && same();
    default: return false;
    }
}

inline bool valid_program(value_description program, aggregate_input domain, auto allowed)
{
    using enum value_operation;
    std::vector<aggregate_input> stack;
    stack.reserve(program.nodes.size());
    std::size_t conditions = 0;
    bool sourced = false;
    for (const auto& node : program.nodes) {
        const auto count = arity(node);
        if (count > stack.size() || !valid_arguments(node, std::span(stack).last(count)))
            return false;
        if (node.operation == field) {
            if (!allowed(node.column)) return false;
            sourced = true;
        }
        if (node.operation == group_key) sourced = true;
        if (node.operation == predicate || node.operation == reduction || node.operation == related_count) {
            if (conditions >= program.conditions.size()
                || (node.operation == related_count) != (program.conditions[conditions].test == relationship_test::count)
                || (node.operation == reduction) != (program.conditions[conditions].test == relationship_test::reduction))
                return false;
            ++conditions;
        }
        stack.resize(stack.size() - count);
        stack.push_back(node.domain);
    }
    return (sourced || conditions) && conditions == program.conditions.size()
        && stack.size() == 1 && stack.back() == domain;
}

inline std::string_view value_separator(value_node node, std::size_t child, bool pg)
{
    using enum value_operation;
    switch (node.operation) {
    case add: return " + ";
    case subtract: return " - ";
    case multiply: return " * ";
    case divide: return " / ";
    case modulo: return " % ";
    case concat: return " || ";
    case equal: return " = ";
    case not_equal: return " <> ";
    case less: return " < ";
    case less_equal: return " <= ";
    case greater: return " > ";
    case greater_equal: return " >= ";
    case logical_and: return " AND ";
    case logical_or: return " OR ";
    case conditional:
        if (child % 2) return " THEN ";
        return child + 1 == node.arguments ? " ELSE " : " WHEN ";
    case round: return pg ? ")::numeric, " : ", ";
    default: return ", ";
    }
}

inline std::string_view value_prefix(value_operation op, bool pg)
{
    using enum value_operation;
    switch (op) {
    case negate: return "(-";
    case logical_not: return "(NOT ";
    case conditional: return "(CASE WHEN ";
    case coalesce: return "COALESCE(";
    case nullif: return "NULLIF(";
    case lower: return "LOWER(";
    case upper: return "UPPER(";
    case length: return "LENGTH(";
    case trim: return "TRIM(";
    case substring: return "SUBSTR(";
    case replace: return "REPLACE(";
    case absolute: return "ABS(";
    case round: return pg ? "ROUND((" : "ROUND(";
    case floor: return pg ? "FLOOR(" : "refql_floor(";
    case ceil: return pg ? "CEIL(" : "refql_ceil(";
    default: return "(";
    }
}

// These leaves are rendered by the caller without a scalar check.
inline bool external_value(value_operation op)
{
    using enum value_operation;
    return op == group_key || op == reduction || op == related_count;
}

// Build sibling links in one postfix scan. Every node is rendered once,
// including operands wrapped by PostgreSQL's intermediate range checks.
template<class Column, class Condition>
inline void append_program(builder& out, value_description program, char prefix,
                           std::size_t& slot, Column column, Condition condition)
{
    using enum value_operation;
    const auto nodes = program.nodes;
    const bool pg = prefix == '$';
    struct links { std::size_t first = 0, next = 0; };
    std::vector<links> children(nodes.size());
    struct frame { std::size_t index, stage = 0, child = 0; bool divisor = false, pass_through = false; };
    std::vector<frame> stack;
    stack.reserve(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto count = arity(nodes[i]);
        std::size_t next = 0;
        while (count--) {
            auto child = stack.back().index;
            stack.pop_back();
            children[child].next = next;
            next = child;
        }
        children[i].first = next;
        stack.push_back({i});
    }
    std::size_t test = 0;
    while (!stack.empty()) {
        auto& current = stack.back();
        const auto& node = nodes[current.index];
        const auto op = node.operation;
        const auto domain = postgres_domain(node.domain);
        const auto count = arity(node);
        if (!current.stage) {
            if (external_value(op)) {
                if (op == group_key) column(node.column);
                else condition(program.conditions[test++]);
                stack.pop_back();
                continue;
            }
            // SQLite returns an input unchanged or NULL. Keep every input
            // check in its original branch and always guard a divisor.
            if (!pg && !current.divisor && (op == coalesce || op == nullif || op == conditional)) {
                current.pass_through = true;
                auto child = children[current.index].first;
                for (std::size_t i = 0; i < count; ++i) {
                    if (external_value(nodes[child].operation)) {
                        current.pass_through = false;
                        break;
                    }
                    child = children[child].next;
                }
            }
            if (!pg && !current.pass_through)
                out.append(sqlite_check_name(node.domain, current.divisor)).append("(");
            else if (pg && !domain.bounds.empty()) {
                // OFFSET 0 prevents the planner from inlining repeated checks.
                out.append("(SELECT CASE WHEN x.v IS NULL OR x.v").append(domain.bounds)
                    .append(" THEN x.v ELSE ('invalid arithmetic ' || x.v::text)::")
                    .append(domain.type).append(" END FROM (SELECT ");
            }
            // SQLite ROUND returns a double even for float inputs.
            if (!pg && op == round && node.domain == aggregate_input::real32)
                out.append("refql_convert(");
            if (op == field)
                column(node.column);
            else if (op == predicate)
                condition(program.conditions[test++]);
            else if (op == parameter) {
                out.parameter(prefix, ++slot);
                if (pg) out.append("::").append(domain.type);
            } else {
                current.child = children[current.index].first;
                if (op == convert) {
                    const bool truncate = node.domain <= aggregate_input::u64
                        && nodes[current.child].domain >= aggregate_input::real32;
                    out.append(!pg ? "refql_convert(" : truncate ? "TRUNC(" : "(");
                } else
                    out.append(value_prefix(op, pg));
            }
        }
        if (current.stage < count) {
            if (current.stage) out.append(value_separator(node, current.stage, pg));
            auto child = current.child;
            current.child = children[child].next;
            bool divisor = current.stage++ == 1 && (op == divide || op == modulo);
            stack.push_back({child, 0, 0, divisor});
            continue;
        }
        if (count) {
            if (op == conditional) out.append(" END");
            if (op == is_null) out.append(" IS NULL");
            if (op == is_not_null) out.append(" IS NOT NULL");
            if (!pg && op == convert) out.append(",").number(static_cast<std::size_t>(node.domain));
            out.append(")");
            if (!pg && op == round && node.domain == aggregate_input::real32)
                out.append(",").number(static_cast<std::size_t>(node.domain)).append(")");
            if (pg && (op == convert || op == length || op == round || op == floor || op == ceil))
                out.append("::").append(domain.type);
        }
        if (!pg && !current.pass_through)
            out.append(")");
        else if (pg && !domain.bounds.empty())
            out.append(" AS v OFFSET 0) AS x)");
        stack.pop_back();
    }
}

} // namespace refql::sql

#endif // REFQL_SQL_VALUE_H
