#ifndef REFQL_SQL_AST_DETAIL_PARSER_H
#define REFQL_SQL_AST_DETAIL_PARSER_H

#include <refql/sql/ast/detail/builder.hpp>
#include <refql/sql/ast/detail/lexer.hpp>

namespace refql::sql::ast::detail {

class parser
{
    using k = token_kind;
    using error = parse_error_kind;
    using op = binary_operator;

    std::string_view input_;
    const syntax& syntax_;
    std::size_t depth_limit_;
    lexer lexer_;
    builder builder_;
    token current_;
    std::uint32_t end_ = 0;
    std::optional<parse_error> error_;

    constexpr void advance()
    {
        if (error_) return;
        end_ = current_.source.offset + current_.source.length;
        auto next = lexer_.next();
        if (next)
            current_ = *next;
        else {
            error_.emplace(std::move(next.error()));
            current_ = {};
        }
    }

    constexpr bool accept(k kind)
    {
        if (current_.kind != kind) return false;
        advance();
        return true;
    }

    constexpr id fail(error kind, std::string_view message, std::string_view expected = {})
    {
        if (!error_)
            error_.emplace(diagnostic(input_, current_.source, kind, message, expected));
        current_ = {};
        return {};
    }

    constexpr bool require(k kind, std::string_view expected)
    {
        if (accept(kind)) return true;
        if (kind == k::right || kind == k::left)
            fail(error::missing_parenthesis, "missing parenthesis", expected);
        else
            fail(current_.kind == k::end_of_input ? error::unexpected_end : error::unexpected_token,
                 "unexpected token in expression", expected);
        return false;
    }

    constexpr id push(node_value value, std::uint32_t start)
    {
        if (error_) return {};
        source_range range{start, end_ - start};
        auto index = builder_.push(std::move(value), range);
        if (!index) {
            error_.emplace(diagnostic(input_, range, index.error(),
                index.error() == error::node_limit_exceeded ? "SQL node limit exceeded" : "SQL tree too deep"));
            current_ = {};
            return {};
        }
        return *index;
    }

    // Only the syntax of type names is parsed here. Preserve modifiers and
    // spelling for later backend-specific name and type resolution.
    constexpr text_id type_name()
    {
        auto start = current_.source.offset;
        if (!require(k::identifier, "type name")) return {};
        auto second = input_.substr(current_.source.offset, current_.source.length);
        if (current_.kind == k::identifier && (word_is(second, "PRECISION") || word_is(second, "VARYING")))
            advance();
        if (accept(k::left)) {
            if (!require(k::integer, "type modifier")) return {};
            if (accept(k::comma) && !require(k::integer, "scale")) return {};
            if (!require(k::right, ")")) return {};
        }
        return {{start, end_ - start}};
    }

    constexpr child_range list(std::size_t depth, bool allow_empty)
    {
        std::vector<id> children;
        if (!allow_empty || current_.kind != k::right) {
            do {
                children.push_back(expression(0, depth));
                if (error_) return {};
            } while (accept(k::comma));
        }
        if (!require(k::right, ")")) return {};
        return builder_.append(children);
    }

    constexpr id conditional(std::uint32_t start, std::size_t depth)
    {
        std::optional<id> operand, fallback;
        std::vector<id> branches;
        if (current_.kind != k::when_)
            operand = expression(0, depth);
        do {
            if (!require(k::when_, "WHEN")) return {};
            branches.push_back(expression(0, depth));
            if (!require(k::then_, "THEN")) return {};
            branches.push_back(expression(0, depth));
        } while (current_.kind == k::when_);
        if (accept(k::else_))
            fallback = expression(0, depth);
        if (!require(k::end_, "END")) return {};
        return push(case_{operand, builder_.append(branches), fallback}, start);
    }

    constexpr id prefix(std::size_t depth)
    {
        auto [kind, range] = current_;
        auto start = range.offset;
        auto constant = [&](literal_kind type) {
            advance();
            return push(literal{type, {range}}, start);
        };
        auto keyword_value = [&](special_value_kind type) {
            advance();
            return push(special{type}, start);
        };
        auto unary_value = [&](unary_operator operation, int power) {
            advance();
            auto operand = expression(power, depth + 1);
            return push(unary{operation, operand}, start);
        };
        switch (kind) {
        case k::null_: return constant(literal_kind::null);
        case k::true_: case k::false_: return constant(literal_kind::boolean);
        case k::integer: return constant(literal_kind::integer);
        case k::real: return constant(literal_kind::real);
        case k::string: return constant(literal_kind::text);
        case k::blob: return constant(literal_kind::blob);
        case k::current_date: return keyword_value(special_value_kind::current_date);
        case k::current_time: return keyword_value(special_value_kind::current_time);
        case k::current_timestamp: return keyword_value(special_value_kind::current_timestamp);
        case k::plus: return unary_value(unary_operator::positive, 90);
        case k::minus: return unary_value(unary_operator::negative, 90);
        case k::tilde: return unary_value(unary_operator::bitwise_not, syntax_.complement_power);
        case k::not_: return unary_value(unary_operator::logical_not, 30);
        case k::identifier:
            advance();
            if (accept(k::left)) {
                auto args = list(depth + 1, true);
                return push(function{{range}, args}, start);
            }
            return push(column{{range}}, start);
        case k::left: {
            advance();
            auto inner = expression(0, depth + 1);
            require(k::right, ")");
            return inner;
        }
        case k::cast_: {
            advance();
            if (!require(k::left, "(")) return {};
            auto inner = expression(0, depth + 1);
            if (!require(k::as_, "AS")) return {};
            auto type = type_name();
            if (!require(k::right, ")")) return {};
            return push(cast{inner, type}, start);
        }
        case k::case_:
            advance();
            return conditional(start, depth + 1);
        case k::unsupported:
            return fail(error::unsupported_syntax, "unsupported SQL construct");
        case k::end_of_input:
            if (depth == 1) return fail(error::unexpected_end, "empty SQL expression", "expression");
            [[fallthrough]];
        default:
            return fail(error::missing_operand, "missing SQL operand", "expression");
        }
    }

    struct infix
    {
        int power;
        op operation{};
        bool non_associative = false;
    };

    constexpr infix binding(k kind) const
    {
        const bool non_associative = !syntax_.chained_comparisons;
        switch (kind) {
        case k::or_: return {10, op::logical_or};
        case k::and_: return {20, op::logical_and};
        case k::is_: return {syntax_.is_power, {}, non_associative};
        case k::equal: return {40, op::equal, non_associative};
        case k::unequal: return {40, op::not_equal, non_associative};
        case k::less: return {syntax_.relational_power, op::less, non_associative};
        case k::less_equal: return {syntax_.relational_power, op::less_equal, non_associative};
        case k::greater: return {syntax_.relational_power, op::greater, non_associative};
        case k::greater_equal: return {syntax_.relational_power, op::greater_equal, non_associative};
        case k::not_: case k::between_: case k::in_: return {syntax_.membership_power, {}, non_associative};
        case k::concat: return {syntax_.concat_power, op::concat};
        case k::plus: return {60, op::add};
        case k::minus: return {60, op::subtract};
        case k::star: return {70, op::multiply};
        case k::slash: return {70, op::divide};
        case k::percent: return {70, op::modulo};
        case k::double_colon: return {100};
        default: return {-1};
        }
    }

    constexpr id expression(int minimum, std::size_t depth)
    {
        if (depth > depth_limit_)
            return fail(error::nesting_limit_exceeded, "SQL expression nested too deeply");
        auto start = current_.source.offset;
        auto lhs = prefix(depth);
        int previous = -1;
        while (!error_) {
            auto [power, operation, non_associative] = binding(current_.kind);
            if (power < minimum) break;
            if (non_associative && previous == power)
                return fail(error::unexpected_token, "comparison requires explicit grouping");
            previous = power;
            bool negated = accept(k::not_);
            if (accept(k::between_)) {
                auto lower = expression(power + 1, depth + 1);
                if (!require(k::and_, "AND")) return {};
                auto upper = expression(power + 1, depth + 1);
                lhs = push(between{lhs, lower, upper, negated}, start);
            } else if (accept(k::in_)) {
                if (!require(k::left, "(")) return {};
                auto values = list(depth + 1, syntax_.empty_in);
                lhs = push(in{lhs, values, negated}, start);
            } else if (negated) {
                return fail(error::unsupported_syntax, "expected IN or BETWEEN after NOT", "IN or BETWEEN");
            } else if (accept(k::is_)) {
                bool inverse = accept(k::not_);
                if (!require(k::null_, "NULL")) return {};
                lhs = push(null_test{lhs, inverse}, start);
            } else if (accept(k::double_colon)) {
                auto type = type_name();
                lhs = push(cast{lhs, type}, start);
            } else {
                advance();
                auto rhs = expression(power + 1, depth + 1);
                lhs = push(binary{operation, lhs, rhs}, start);
            }
        }
        return lhs;
    }

public:
    constexpr parser(std::string_view input, const syntax& engine, parse_limits limits)
        : input_(input), syntax_(engine), depth_limit_(limits.max_depth),
          lexer_(input, syntax_, limits.max_tokens), builder_(input, limits) {}

    constexpr parse_result run()
    {
        advance();
        expression(0, 1);
        if (!error_ && current_.kind != k::end_of_input) {
            if (current_.kind == k::unsupported)
                fail(error::unsupported_syntax, "unsupported SQL construct");
            else
                fail(error::trailing_input, "trailing input after SQL expression");
        }
        if (error_) return refql::unexpected(std::move(*error_));
        return std::move(builder_).finish();
    }
};

constexpr parse_result parse(std::string_view input, syntax engine, parse_options options)
{
    if (input.size() > options.limits.max_input_bytes || input.size() > id{}.value)
        return refql::unexpected(diagnostic(input, {}, parse_error_kind::input_limit_exceeded, "SQL input too large"));
    if (auto nul = input.find('\0'); nul != input.npos)
        return refql::unexpected(diagnostic(input, {static_cast<std::uint32_t>(nul), 1},
                                            parse_error_kind::unexpected_character, "embedded NUL"));
    // Both descent and recursive formatting use the native stack.
    options.limits.max_depth = std::min<std::size_t>(options.limits.max_depth, 256);
    return parser(input, engine, options.limits).run();
}

} // namespace refql::sql::ast::detail

#endif // REFQL_SQL_AST_DETAIL_PARSER_H
