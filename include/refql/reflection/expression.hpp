#ifndef REFQL_REFLECTION_EXPRESSION_H
#define REFQL_REFLECTION_EXPRESSION_H

#include <refql/query/temporal.hpp>
#include <refql/query/json.hpp>
#include <refql/sql/ast.hpp>
#include <refql/sql/ast/detail/builder.hpp>

#include <charconv>
#include <cmath>

namespace refql::detail {

namespace ast = sql::ast;

// Generate source ranges and postorder nodes together. Schema constants are
// explicit input to this conversion. Query parameters still use the M25 path.
template<table_entity T, bool Generating = false>
class schema_builder
{
    using id = ast::id;
    using op = ast::binary_operator;
    using value = value_operation;
    ast::detail::builder builder_{{}, {}};

    constexpr std::string& text() { return builder_.text(); }
    constexpr std::uint32_t position()
    {
        if (text().size() > ast::parse_limits{}.max_input_bytes)
            throw std::length_error("refql: schema expression too large");
        return static_cast<std::uint32_t>(text().size());
    }

    constexpr ast::source_range range(std::uint32_t start) { return {start, position() - start}; }

    constexpr id push(std::uint32_t start, ast::node_value node)
    {
        auto result = builder_.push(std::move(node), range(start));
        if (!result) throw std::length_error("refql: schema expression exceeds tree limits");
        return *result;
    }

    template<class Owner, class Role, std::size_t Index>
    constexpr id field_node()
    {
        static_assert(std::same_as<Owner, T> && std::same_as<Role, unqualified>,
                      "refql: expected an unqualified column of the schema table");
        if constexpr (Generating && std::same_as<Owner, T>)
            static_assert(entity_descriptor<T>::columns[Index].write != column_write::generated,
                          "refql: generated columns cannot depend on generated columns");
        auto start = position();
        ast::detail::quote(text(), entity_descriptor<T>::columns[Index].name, '"');
        return push(start, ast::column{{range(start)}});
    }

    template<std::meta::info Member, class Role>
    constexpr id emit(field_expression<Member, Role>)
    {
        using F = field_expression<Member, Role>;
        return field_node<typename F::owner_type, Role, F::index>();
    }

    template<value Op, typed_field F>
    constexpr id emit(calendar_field<Op, F> field) { return emit(field.expression()); }

    // A schema path is frozen by schema_expr. Keep each segment as a
    // literal so backend lowering never parses a user-provided SQL path.
    template<value Op, class V, typed_field D>
    constexpr id emit(const json_function<Op, V, D>& e)
    {
        static_assert(Op == value::json_exists || Op == value::json_is_null || Op == value::json_type ||
                      (Op == value::json_value && (std::same_as<V, int> || std::same_as<V, std::int64_t>
                       || std::same_as<V, std::string> || std::same_as<V, bool>)),
                      "refql: unsupported persistent JSON operation or result type");
        if (!e.path.valid() || !e.path.size()) throw std::invalid_argument("refql: invalid schema JSON path");
        auto start = position();
        text() += D::value_type::binary ? "refql_jsonb_" : "refql_json_";
        if constexpr (Op == value::json_exists) text() += "exists";
        else if constexpr (Op == value::json_is_null) text() += "null";
        else if constexpr (Op == value::json_type) text() += "kind";
        else if constexpr (std::same_as<V, std::string>) text() += "text";
        else if constexpr (std::same_as<V, bool>) text() += "bool";
        else text() += sizeof(V) == 4 ? "int" : "bigint";
        ast::text_id name{range(start)};
        text() += '(';
        std::vector<id> args{emit(e.document)};
        auto add = [&](auto part) {
            text() += ", ";
            args.push_back(emit(part));
        };
        e.path.visit([&](auto key) { add(std::string(key)); }, add);
        text() += ')';
        return push(start, ast::function{name, builder_.append(args)});
    }

    template<auto Build>
    constexpr id emit(schema_token<Build>) { return emit(Build()); }

    constexpr id emit(clock_value value)
    {
        auto start = position();
        text() += value == current_date ? "CURRENT_DATE" :
                  value == current_time ? "CURRENT_TIME" : "CURRENT_TIMESTAMP";
        return push(start, ast::special{static_cast<ast::special_value_kind>(value)});
    }

    template<decimal_value V> constexpr id emit(V v) { return emit(v.raw()); }

    template<class V> requires (std::is_arithmetic_v<V> || std::same_as<V, std::string>)
    constexpr id emit(const V& v)
    {
        using kind = ast::literal_kind;
        auto start = position();
        if constexpr (std::same_as<V, std::string>) {
            if (v.contains('\0')) throw std::invalid_argument("refql: embedded NUL in schema constant");
            ast::detail::quote(text(), v, '\'');
            return push(start, ast::literal{kind::text, {range(start)}});
        } else if constexpr (std::same_as<V, bool>) {
            text() += v ? "TRUE" : "FALSE";
            return push(start, ast::literal{kind::boolean, {range(start)}});
        } else {
            if constexpr (std::floating_point<V>)
                if (!std::isfinite(v)) throw std::invalid_argument("refql: non-finite schema constant");
            char buffer[64];
            auto [end, ec] = std::to_chars(buffer, buffer + sizeof buffer, v);
            if (ec != std::errc{}) throw std::invalid_argument("refql: invalid schema constant");
            std::string_view spelling(buffer, end);
            text() += spelling;
            if constexpr (std::floating_point<V>)
                if (spelling.find_first_of(".eE") == spelling.npos) text() += ".0";
            bool negative = spelling.front() == '-';
            auto digits = start + negative;
            auto literal = push(digits, ast::literal{std::integral<V> ? kind::integer : kind::real, {range(digits)}});
            if (negative) return push(start, ast::unary{ast::unary_operator::negative, literal});
            return literal;
        }
    }

    constexpr id binary(std::uint32_t start, id left, op operation, const auto& right)
    {
        text() += ' ';
        text() += ast::detail::binary_symbols[static_cast<unsigned>(operation)];
        text() += ' ';
        auto rhs = emit(right);
        text() += ')';
        return push(start, ast::binary{operation, left, rhs});
    }

    constexpr id unary(ast::unary_operator operation, const auto& child)
    {
        auto start = position();
        text() += '(';
        text() += ast::detail::unary_symbols[static_cast<unsigned>(operation)];
        text() += ' ';
        auto operand = emit(child);
        text() += ')';
        return push(start, ast::unary{operation, operand});
    }

    constexpr id test(std::uint32_t start, id operand, bool negated)
    {
        text() += negated ? " IS NOT NULL)" : " IS NULL)";
        return push(start, ast::null_test{operand, negated});
    }

    template<class L, value Op, class R>
    constexpr id emit(const arithmetic_expression<L, Op, R>& expr)
    {
        if constexpr (Op == value::negate)
            return unary(ast::unary_operator::negative, expr.left);
        else {
            constexpr op operations[]{op::add, op::subtract, op::multiply, op::divide, op::modulo};
            auto start = position();
            text() += '(';
            return binary(start, emit(expr.left), operations[int(Op) - int(value::add)], expr.right);
        }
    }

    template<class P> constexpr id emit(const condition_value<P>& e) { return emit(e.predicate); }
    template<class P> constexpr id emit(const negation<P>& e)
    { return unary(ast::unary_operator::logical_not, e.child); }

    static constexpr op comparisons[]{op::equal, op::not_equal, op::less, op::less_equal,
                                      op::greater, op::greater_equal};

    template<class Owner, class Role, std::size_t Index, expression_op Op, class V>
    constexpr id emit(const comparison<Owner, Role, Index, Op, V>& e)
    {
        auto start = position();
        text() += '(';
        auto left = field_node<Owner, Role, Index>();
        if constexpr (Op == expression_op::is_null || Op == expression_op::is_not_null)
            return test(start, left, Op == expression_op::is_not_null);
        else {
            static_assert(Op <= expression_op::greater_equal, "refql: unsupported schema comparison");
            return binary(start, left, comparisons[int(Op)], e.operand);
        }
    }

    template<class L, class R, expression_op Op>
    constexpr id emit(column_comparison<L, R, Op>)
    {
        auto start = position();
        text() += '(';
        return binary(start, emit(L{}), comparisons[int(Op)], R{});
    }

    template<expression_op Op, class L, class R>
    constexpr id emit(const binary_predicate<Op, L, R>& e)
    {
        auto start = position();
        text() += '(';
        return binary(start, emit(e.left), Op == expression_op::logical_and ? op::logical_and : op::logical_or, e.right);
    }

    static constexpr std::string_view name(value operation)
    {
        switch (operation) {
        case value::date_part: return "utc_date";
        case value::start_month: return "utc_month";
        case value::start_year: return "utc_year";
        case value::lower: return "lower";
        case value::upper: return "upper";
        case value::trim: return "trim";
        case value::length: return "length";
        case value::absolute: return "abs";
        case value::coalesce: return "coalesce";
        case value::nullif: return "nullif";
        case value::substring: return "substr";
        case value::replace: return "replace";
        case value::round: return "round";
        case value::floor: return "floor";
        case value::ceil: return "ceil";
        default: return {};
        }
    }

    template<value Op, class V, class... A>
    constexpr id emit(const scalar_function<Op, V, A...>& e)
    {
        auto start = position();
        constexpr auto count = sizeof...(A);
        if constexpr (Op == value::date_part || Op == value::start_month || Op == value::start_year) {
            static_assert(((typed_field<A> && std::same_as<scalar_type_t<A>, std::chrono::sys_seconds>) && ...),
                          "refql: temporal schema functions require a whole-second column");
        }
        static_assert(Op != value::statement_time, "refql: statement time is unavailable in schema expressions");
        if constexpr (Op == value::decimal_add || Op == value::decimal_subtract || Op == value::decimal_multiply) {
            static_assert(Op == value::decimal_multiply || ((decimal_traits<scalar_type_t<A>>::scale == V::scale) && ...),
                          "refql: mixed scale schema arithmetic needs an explicit conversion");
            static_assert(((!scalar_item<A> || typed_field<A>) && ...),
                          "refql: persistent decimal arithmetic requires direct fields or literals");
            static_assert(Op != value::decimal_multiply || (decimal_traits<scalar_type_t<A>>::scale + ...) == V::scale,
                          "refql: persistent decimal products must keep their natural scale");
            text() += "decimal_checked";
            ast::text_id marker{range(start)};
            text() += '(';
            auto begin = position();
            text() += '(';
            constexpr auto operation = Op == value::decimal_add ? op::add :
                                       Op == value::decimal_subtract ? op::subtract : op::multiply;
            auto child = binary(begin, emit(std::get<0>(e.args)), operation, std::get<1>(e.args));
            text() += ')';
            return push(start, ast::function{marker, builder_.append(std::array{child})});
        } else if constexpr (Op == value::conditional) {
            text() += "CASE";
            std::array<id, count> args;
            std::size_t n = 0;
            auto add = [&](const auto& arg) {
                text() += n % 2 ? " THEN " : n + 1 == count ? " ELSE " : " WHEN ";
                args[n++] = emit(arg);
            };
            std::apply([&](const auto&... x) { (add(x), ...); }, e.args);
            text() += " END";
            ast::case_ result{{}, builder_.append(std::span(args).first(count - count % 2)), {}};
            if constexpr (count % 2) result.fallback = args.back();
            return push(start, result);
        } else if constexpr (Op == value::convert) {
            text() += "CAST(";
            auto operand = emit(std::get<0>(e.args));
            text() += " AS ";
            auto target = position();
            if constexpr (std::same_as<V, double>) text() += "double precision";
            else if constexpr (std::same_as<V, float>) text() += "real";
            else text() += sizeof(V) > 4 ? "bigint" : "integer";
            ast::text_id type{range(target)};
            text() += ')';
            return push(start, ast::cast{operand, type});
        } else if constexpr (Op == value::logical_not) {
            return unary(ast::unary_operator::logical_not, std::get<0>(e.args));
        } else if constexpr (Op == value::is_null || Op == value::is_not_null) {
            text() += '(';
            return test(start, emit(std::get<0>(e.args)), Op == value::is_not_null);
        } else if constexpr (Op == value::concat) {
            text().append(count - 1, '(');
            auto left = emit(std::get<0>(e.args));
            [&]<std::size_t... I>(std::index_sequence<I...>) {
                ((left = binary(start + count - 2 - I, left, op::concat, std::get<I + 1>(e.args))), ...);
            }(std::make_index_sequence<count - 1>{});
            return left;
        } else if constexpr (Op >= value::equal && Op <= value::logical_or) {
            constexpr auto operation = Op == value::logical_and ? op::logical_and :
                Op == value::logical_or ? op::logical_or : comparisons[int(Op) - int(value::equal)];
            text() += '(';
            return binary(start, emit(std::get<0>(e.args)), operation, std::get<1>(e.args));
        } else {
            static_assert(!name(Op).empty(), "refql: unsupported schema function");
            text() += name(Op);
            ast::text_id function_name{range(start)};
            text() += '(';
            std::array<id, count> args;
            std::size_t n = 0;
            auto add = [&](const auto& arg) {
                if (n) text() += ", ";
                args[n++] = emit(arg);
            };
            std::apply([&](const auto&... x) { (add(x), ...); }, e.args);
            text() += ')';
            return push(start, ast::function{function_name, builder_.append(args)});
        }
    }

public:
    constexpr ast::tree build(const auto& expression)
    {
        emit(expression);
        return std::move(builder_).finish();
    }
};

} // namespace refql::detail

namespace refql {

template<table_entity T, class Expression>
[[nodiscard]] constexpr sql::ast::tree make_expression_tree(const Expression& expression)
{
    return detail::schema_builder<T>{}.build(expression);
}

template<table_entity T, auto Build>
[[nodiscard]] consteval auto describe_expression()
{
    return sql::ast::make_static_tree<[]{ return make_expression_tree<T>(Build()); }>();
}

template<table_entity T, class DB>
[[nodiscard]] auto inspect_expressions(DB& db, sql::ast::parse_options options = {})
{
    return inspect_expressions(db, entity_descriptor<T>::table_name, options);
}

} // namespace refql

#endif // REFQL_REFLECTION_EXPRESSION_H
