#ifndef REFQL_SCHEMA_EXPRESSION_H
#define REFQL_SCHEMA_EXPRESSION_H

#include <refql/reflection/expression.hpp>
#include <refql/sql/ast/statement.hpp>

namespace refql::detail {

template<class E, class S>
consteval bool schema_scope()
{
    if constexpr (predicate<E>) return predicate_for<E, S>;
    else return scalar_item<E> && value_allowed<S, E>();
}

// The lambda type identifies the constants as well as the expression shape.
// Only column locations are substituted when rendering a qualified query.
template<auto Build>
struct schema_token : scalar_tag
{
    using expression = std::remove_cvref_t<decltype(Build())>;
    using value_type = std::conditional_t<predicate<expression>, bool, scalar_type_t<expression>>;
    static_assert(predicate<expression> || scalar_item<expression>, "refql: expected a schema expression");

    template<class S>
    static consteval std::size_t source()
    {
        template for (constexpr auto i : std::views::iota(std::size_t{}, S::size)) {
            using T = typename S::template source_at<i>::entity_type;
            if constexpr (schema_scope<expression, single_scope<T, unqualified>>()) return i;
        }
        return S::size;
    }

    template<class S>
    static consteval bool accepts()
    {
        return schema_scope<expression, S>() && source<S>() < S::size;
    }

    template<class S>
    static consteval bool nullable()
    {
        return predicate<expression> || nullable_value<S, expression>();
    }

    static constexpr std::size_t node_count() { return 1; }
    void visit(auto&) const {}

    template<class T>
    static consteval const ast::schema_fragment& fragment()
    {
        static constexpr auto tree = describe_expression<T, Build>();
        static constexpr auto fields = [] consteval {
            std::vector<std::size_t> indices;
            for (const auto& node : tree.view().nodes()) {
                if (auto literal = std::get_if<ast::literal>(&node.value)) {
                    if (tree.view().text(literal->value).contains('\\'))
                        throw "refql: session-dependent escape in schema expression";
                }
                auto field = std::get_if<ast::column>(&node.value);
                if (!field) continue;
                auto name = tree.view().text(field->name);
                std::size_t index = 0;
                for (auto& column : entity_descriptor<T>::columns) {
                    std::string quoted;
                    ast::detail::quote(quoted, column.name, '"');
                    if (quoted == name) break;
                    ++index;
                }
                if (index == entity_descriptor<T>::columns.size()) throw "refql: unknown schema field";
                indices.push_back(index);
            }
            if (indices.empty()) throw "refql: schema expression requires a field";
            return std::define_static_array(indices);
        }();
        static constexpr ast::schema_fragment result{tree, fields};
        return result;
    }

    template<class S>
    constexpr void emit(value_storage& storage) const
    {
        constexpr auto i = source<S>();
        using T = typename S::template source_at<i>::entity_type;
        storage.nodes.push_back({scalar_domain<value_type>(), i, fragment<T>()});
    }
};

} // namespace refql::detail

namespace refql {

template<auto Build>
inline constexpr detail::schema_token<Build> schema_expr{};

template<class Predicate>
struct check
{
    detail::identifier name;
    Predicate predicate;
};

template<class Predicate>
check(const char*, Predicate) -> check<Predicate>;

namespace detail {

template<class P, class... Terms>
struct index_spec
{
    identifier name;
    std::tuple<Terms...> terms;
    P predicate;
    bool unique_key{};

    constexpr auto unique(this auto self)
    {
        self.unique_key = true;
        return self;
    }

    template<class Filter> requires std::same_as<P, no_operand>
    constexpr auto where(this auto self, Filter filter)
    {
        return index_spec<Filter, Terms...>{self.name, std::move(self.terms), std::move(filter), self.unique_key};
    }
};

} // namespace detail

template<class... Terms>
struct index : detail::index_spec<detail::no_operand, Terms...>
{
    static_assert(sizeof...(Terms) > 0, "refql: an index requires at least one key");
    consteval index(detail::identifier name, Terms... keys)
        : detail::index_spec<detail::no_operand, Terms...>{name, {std::move(keys)...}, {}} {}
};

template<class... Items>
struct schema
{
    std::tuple<Items...> items;
    consteval explicit schema(Items... entries) : items(std::move(entries)...) {}
};

} // namespace refql

#endif // REFQL_SCHEMA_EXPRESSION_H
