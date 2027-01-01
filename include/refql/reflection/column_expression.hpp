#ifndef REFQL_COLUMN_EXPRESSION_H
#define REFQL_COLUMN_EXPRESSION_H

#include <refql/reflection/expression.hpp>
#include <refql/sql/ast/statement.hpp>

namespace refql::detail {

// Resolve field indices only after the containing class is complete.
template<class T, std::meta::info Field>
constexpr auto column_formula()
{
    using member = [:std::meta::type_of(Field):];
    using V = typename unwrap_optional<member>::type;
    constexpr auto generated = annotation<generated_column>(Field);
    constexpr auto clock = annotation<default_expression>(Field);
    constexpr auto literal = annotation<default_value>(Field);
    if constexpr (generated.has_value()) {
        constexpr auto expression = [:generated->expression:];
        using E = std::remove_cv_t<decltype(expression)>;
        static_assert(typed_field<E> || computed<E>, "refql: expected a column expression");
        static_assert(std::same_as<typename E::value_type, V>, "refql: incompatible generated type");
        static_assert(is_optional<member> || !nullable_value<single_scope<T, void>, E>(),
                      "refql: nullable formula requires an optional column");
        return expression;
    } else if constexpr (clock.has_value()) {
        return clock->value;
    } else if constexpr (literal->text != nullptr) {
        return std::string(literal->text);
    } else {
        constexpr auto value = [:literal->literal:];
        if constexpr (std::floating_point<V>)
            static_assert(std::isfinite(value), "refql: non-finite default");
        return value;
    }
}

template<class T, std::meta::info Field>
constexpr ast::column_expression column_expression_for(std::size_t index)
{
    using member = [:std::meta::type_of(Field):];
    using V = typename unwrap_optional<member>::type;
    constexpr auto generated = annotation<generated_column>(Field);
    constexpr auto storage = generated ? generated->storage : generation_storage::stored;
    constexpr auto build = [] {
        return schema_builder<T, annotation<generated_column>(Field).has_value()>{}.build(column_formula<T, Field>());
    };
    if constexpr (std::floating_point<V>) {
        // Floating-point to_chars is not constexpr. Format once per descriptor.
        static const auto tree = build();
        return {index, tree, storage};
    } else {
        static constexpr auto tree = ast::make_static_tree<build>();
        return {index, tree, storage, !generated && std::same_as<V, std::chrono::sys_seconds>};
    }
}

template<class T>
constexpr std::span<const ast::column_expression> column_expressions()
{
    using D = entity_descriptor<T>;
    constexpr auto count = std::ranges::count_if(D::columns, [](auto& c) {
        return c.write == column_write::defaulted || c.write == column_write::generated;
    });
    if constexpr (count == 0) {
        return {};
    } else {
        constexpr auto build = [] {
            std::array<ast::column_expression, count> out{};
            std::size_t i = 0, index = 0;
            template for (constexpr auto field : D::members) {
                if constexpr (has_default(field) || annotation<generated_column>(field).has_value())
                    out[i++] = column_expression_for<T, field>(index);
                ++index;
            }
            return out;
        };
        constexpr bool floating = [] consteval {
            template for (constexpr auto field : D::members) {
                using member = [:std::meta::type_of(field):];
                if constexpr (std::floating_point<typename unwrap_optional<member>::type>)
                    if (has_default(field) || annotation<generated_column>(field)) return true;
            }
            return false;
        }();
        if constexpr (floating) {
            static const auto definitions = build();
            return definitions;
        } else {
            static constexpr auto definitions = build();
            return definitions;
        }
    }
}

} // namespace refql::detail

#endif // REFQL_COLUMN_EXPRESSION_H
