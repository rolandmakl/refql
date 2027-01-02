#ifndef REFQL_SQL_VALUE_H
#define REFQL_SQL_VALUE_H

#include <vector>
#include <refql/query/description.hpp>
#include "builder.hpp"
#include "temporal.hpp"
#include "decimal.hpp"
#include "json.hpp"
#include "document.hpp"
#include "temporal_schema.hpp"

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
    if (ast::decimal_domain(domain)) return {"bigint"};
    switch (domain) {
    case json_text: return {"json"};
    case json_binary: return {"jsonb"};
    case json_category: return {"integer"};
    case date: return {"date"};
    case clock_time: return {"time"};
    case timestamp: case timestamp_ms: case timestamp_us: return {"timestamptz"};
    case span_days: case span_hours: case span_minutes: case span_seconds: case span_ms: case span_us:
        return {"bigint"};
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
    if (ast::decimal_domain(domain)) return "refql_i64";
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
    case clock_time: return "refql_time";
    case date: case timestamp: case timestamp_ms: case timestamp_us:
    case span_days: case span_hours: case span_minutes: case span_seconds: case span_ms: case span_us:
        return "refql_i64";
    default: return nullptr;
    }
}

// Called only after checking all relative edges. Walk direct children in
// argument order without materializing a stack of intermediate domains.
inline bool valid_arguments(const ast::scalar_node& node)
{
    auto* first = &node - node.links.first;
    const auto count = node.arity();
    auto arg = [&](unsigned i) {
        auto* p = first;
        while (i--) p += p->links.next;
        return p->domain;
    };
    using enum value_operation;
    using enum aggregate_input;
    const auto type = node.domain;
    const auto numeric = [](auto d) { return d >= i8 && d <= real64; };
    const auto same = [&] {
        auto* child = first;
        for (std::size_t i = 0; i < count; ++i) {
            if (child->domain != type) return false;
            child += child->links.next;
        }
        return true;
    };
    const bool ordered = numeric(type) || type == text || ast::decimal_domain(type) || ast::temporal_domain(type);
    if (node.operation == schema_value)
        return node.fragment && !node.fragment->fields.empty() && (ordered || type == boolean || type == json_category);
    if (node.arguments && node.arguments != count) return false;
    if (json_operation(node.operation)) return valid_json(node);
    if (decimal_operation(node.operation))
        return valid_decimal(node, arg(0), count == 2 ? arg(1) : aggregate_input::none);
    if (ast::temporal_operation(node.operation))
        return ast::valid_temporal(node.operation, type, count ? arg(0) : aggregate_input::none,
                                  count == 2 ? arg(1) : aggregate_input::none);
    switch (node.operation) {
    case related_count: return type == i64;
    case reduction: return ordered;
    case field: case parameter: case group_key: return ordered || type == boolean || ast::document_domain(type) || type == json_category;
    case predicate: return type == boolean;
    case negate:
        return same() && (numeric(type) || ast::decimal_domain(type)) && type != u8 && type != u16 && type != u32 && type != u64;
    case modulo: return same() && type >= i8 && type <= u64;
    case absolute: return same() && (numeric(type) || ast::decimal_domain(type) || ast::duration_domain(type));
    case add: case subtract: case multiply: case divide: return same() && numeric(type);
    case convert: return numeric(type) && numeric(arg(0));
    case coalesce: case concat: return count >= 2 && same() && (node.operation != concat || type == text);
    case nullif: return same();
    case conditional: {
        if (count < 2) return false;
        auto* child = first;
        for (std::size_t i = 0; i < count; ++i) {
            if (child->domain != (i % 2 == 0 && i + 1 < count ? boolean : type)) return false;
            child += child->links.next;
        }
        return true;
    }
    case lower: case upper: case trim: case replace: return same() && type == text;
    case length: return arg(0) == text && type == i64;
    case substring:
        return (count == 2 || count == 3) && type == text && arg(0) == text
            && arg(1) == i32 && (count == 2 || arg(2) == i32);
    case round: return (type == real32 || type == real64) && arg(0) == type && arg(1) == i32;
    case floor: case ceil: return (type == real32 || type == real64) && same();
    case equal: case not_equal: case less: case less_equal: case greater: case greater_equal:
        return type == boolean && arg(0) == arg(1);
    case is_null: case is_not_null: return type == boolean;
    case logical_not: case logical_and: case logical_or: return type == boolean && same();
    default: return false;
    }
}

inline bool valid_program(ast::scalar_view program, aggregate_input domain, auto allowed)
{
    using enum value_operation;
    if (program.nodes.empty() || !ast::valid_links(program.nodes)) return false;
    std::size_t conditions = 0;
    bool sourced = false;
    for (const auto& node : program.nodes) {
        if (!valid_arguments(node))
            return false;
        if (node.operation == field) {
            if (!allowed(node.column)) return false;
            sourced = true;
        }
        if (node.operation == schema_value) {
            for (auto index : node.fragment->fields)
                if (!allowed(column_ref{node.arguments, index})) return false;
            sourced = true;
        }
        if (node.operation == group_key || node.operation == statement_time) sourced = true;
        if (node.operation == predicate || node.operation == reduction || node.operation == related_count) {
            if (conditions >= program.conditions.size()
                || (node.operation == related_count) != (program.conditions[conditions].test == relationship_test::count)
                || (node.operation == reduction) != (program.conditions[conditions].test == relationship_test::reduction))
                return false;
            ++conditions;
        }
    }
    return (sourced || conditions) && conditions == program.conditions.size()
        && program.nodes.back().domain == domain;
}

inline std::string_view value_separator(const ast::scalar_node& node, const ast::scalar_node& child, bool pg)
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
        if (child.odd) return " THEN ";
        return !child.links.next ? " ELSE " : " WHEN ";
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

template<class Column, class Condition>
inline void append_program(builder& out, ast::scalar_view program, char prefix,
                           std::size_t& slot, Column column, Condition condition)
{
    using enum value_operation;
    const auto nodes = program.nodes;
    const bool pg = prefix == '$';
    auto divisor = [](const ast::scalar_node& node) {
        if (!node.odd || !node.links.parent) return false;
        const auto parent = (&node)[node.links.parent].operation;
        return parent == divide || parent == modulo;
    };
    auto checked = [&](const ast::scalar_node& node) {
        if (ast::document_domain(node.domain) || node.domain == aggregate_input::json_category) return false;
        if (pg || node.native_test || node.operation == schema_value) return false;
        auto op = node.operation;
        // A JSON decoder already checks width and storage class. Keep
        // the additional zero test when this value is a divisor.
        if (op == json_value && sqlite_json_check(node.domain, out.json_support)) return divisor(node);
        if ((op != coalesce && op != nullif && op != conditional) || divisor(node)) return true;
        // A pass-through needs a wrapper when a branch supplies an unchecked value.
        for (auto *p = &node - node.links.first;; p += p->links.next) {
            if (external_value(p->operation)) return true;
            if (!p->links.next) return false;
        }
    };
    std::vector<std::size_t> json_offsets;
    std::size_t test = 0;
    auto enter = [&](const ast::scalar_node& node) {
        const auto op = node.operation;
        if (decimal_operation(op)) return append_decimal(out, node, pg, segment::before);
        if (ast::temporal_operation(op)) return append_temporal(out, node, pg, segment::before);
        if (external_value(op)) {
            if (op == group_key) column(node.column);
            else condition(program.conditions[test++]);
            return;
        }
        const auto domain = postgres_domain(node.domain);
        if (checked(node))
            out.append(sqlite_check_name(node.domain, divisor(node))).append("(");
        else if (pg && op != schema_value && !domain.bounds.empty()) {
            // OFFSET 0 prevents the planner from inlining repeated checks.
            out.append("(SELECT CASE WHEN x.v IS NULL OR x.v").append(domain.bounds)
                .append(" THEN x.v ELSE ('invalid arithmetic ' || x.v::text)::")
                .append(domain.type).append(" END FROM (SELECT ");
        }
        if (json_operation(op)) {
            json_offsets.push_back(out.size());
            return;
        }
        // SQLite ROUND returns a double even for float inputs.
        if (!pg && op == round && node.domain == aggregate_input::real32)
            out.append("refql_convert(");
        if (op == schema_value) {
            // Fixed SQL tokens come exclusively from the compile-time schema
            // builder. Render column leaves with the query source aliases.
            auto tree = node.fragment->expression;
            auto fields = node.fragment->fields;
            append_schema_fragment(out, tree, pg, [&](const auto&) {
                column(column_ref{node.arguments, fields.front()});
                fields = fields.subspan(1);
            });
        } else if (op == field) {
            // TIMESTAMPTZ has no record of the C++ field precision.
            // Reject invalid input even if extraction would hide it.
            auto type = node.domain;
            if (pg && (ast::instant_domain(type) || type == aggregate_input::date)) {
                out.append("(CASE WHEN NOT isfinite(");
                column(node.column);
                out.append(")");
                if (type == aggregate_input::timestamp || type == aggregate_input::timestamp_ms) {
                    // A fixed-width bin checks fractional precision without
                    // converting the date through a session time zone.
                    out.append(type == aggregate_input::timestamp ? " OR date_bin(interval '1 second', "
                                                                 : " OR date_bin(interval '1 millisecond', ");
                    column(node.column);
                    out.append(", timestamptz '2000-01-01 00:00:00+00') <> ");
                    column(node.column);
                }
                out.append(" THEN ('invalid temporal value ' || ");
                column(node.column);
                out.append("::text)::").append(domain.type).append(" ELSE ");
                column(node.column);
                out.append(" END)");
            } else if (pg && ast::decimal_domain(type)) {
                // A later NUMERIC-to-BIGINT cast would otherwise silently
                // round fractional input from a mismatched physical column.
                out.append("(CASE WHEN pg_typeof(");
                column(node.column);
                out.append(") = 'bigint'::regtype THEN ");
                column(node.column);
                out.append(" ELSE ('invalid decimal coefficient type ' || pg_typeof(");
                column(node.column);
                out.append(")::text)::bigint END)");
            } else column(node.column);
        } else if (op == predicate)
            condition(program.conditions[test++]);
        else if (op == parameter) {
            if (!pg && ast::document_domain(node.domain))
                document_parameter(out, prefix, ++slot, node.domain == aggregate_input::json_binary ?
                                   document_storage::binary : document_storage::text);
            else out.parameter(prefix, ++slot);
            if (pg) out.append("::").append(domain.type);
        } else {
            if (op == convert) {
                const bool truncate = node.domain <= aggregate_input::u64
                    && (&node - node.links.first)->domain >= aggregate_input::real32;
                out.append(!pg ? "refql_convert(" : truncate ? "TRUNC(" : "(");
            } else
                out.append(value_prefix(op, pg));
        }
    };
    auto between = [&](const ast::scalar_node& parent, const ast::scalar_node& child) {
        if (json_operation(parent.operation)) {
            json_offsets.push_back(out.size());
            return;
        }
        if (decimal_operation(parent.operation)) return append_decimal(out, parent, pg, segment::between);
        if (ast::temporal_operation(parent.operation)) return append_temporal(out, parent, pg, segment::between);
        out.append(value_separator(parent, child, pg));
    };
    auto leave = [&](const ast::scalar_node& node) {
        const auto op = node.operation;
        if (decimal_operation(op)) return append_decimal(out, node, pg, segment::after);
        if (ast::temporal_operation(op)) return append_temporal(out, node, pg, segment::after);
        if (external_value(op) || op == schema_value) return;
        const auto domain = postgres_domain(node.domain);
        if (json_operation(op))
            finish_json(out, node, pg, json_offsets, domain.type);
        else if (node.links.first) {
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
        if (checked(node))
            out.append(")");
        else if (pg && !domain.bounds.empty())
            out.append(" AS v OFFSET 0) AS x)");
    };
    ast::traverse(nodes, enter, between, leave);
}

} // namespace refql::sql

#endif // REFQL_SQL_VALUE_H
