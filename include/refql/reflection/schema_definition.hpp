#ifndef REFQL_SCHEMA_DEFINITION_H
#define REFQL_SCHEMA_DEFINITION_H

#include <refql/reflection/schema_expression.hpp>

namespace refql::detail {

// Discover the optional customization only after the record is complete.
// Never retain a tuple that could contain a temporary string or vector.
template<class T>
consteval auto schema_items()
{
    if constexpr (requires { schema_of(std::type_identity<T>{}); }) {
        static_assert(table_entity<T>, "refql: a view cannot declare checks or indexes");
        return schema_of(std::type_identity<T>{}).items;
    } else {
        return std::tuple{};
    }
}

template<class T, class Role, std::size_t Index, sort_direction Direction>
constexpr auto index_key(ordering<T, Role, Index, Direction>)
{
    return std::pair{field_expression<entity_descriptor<T>::members[Index], Role>{},
                     Direction == sort_direction::ascending ? index_order::ascending : index_order::descending};
}

template<class E>
constexpr auto index_key(scalar_order<E> key)
{
    return std::pair{std::move(key.value), key.direction == sort_direction::ascending
        ? index_order::ascending : index_order::descending};
}

template<class E>
constexpr auto index_key(E key) { return std::pair{std::move(key), index_order::native}; }

template<class T, std::size_t I>
struct schema_entry
{
    static consteval auto item() { return std::get<I>(schema_items<T>()); }
    using spec = decltype(item());
    static constexpr bool is_index = requires(spec s) { s.terms; };

    static consteval ast::tree_view predicate_tree()
    {
        using P = decltype(item().predicate);
        if constexpr (std::same_as<P, no_operand>) {
            return {};
        } else {
            static_assert((predicate<P> || scalar_bool<P> || (typed_field<P> && std::same_as<scalar_type_t<P>, bool>))
                          && schema_scope<P, single_scope<T, unqualified>>(),
                          "refql: expected a row-local Boolean schema predicate");
            static constexpr auto tree = describe_expression<T, [] { return item().predicate; }>();
            return tree;
        }
    }

    template<std::size_t J>
    static consteval ast::index_term term()
    {
        static constexpr auto get = [] { return index_key(std::get<J>(item().terms)); };
        using E = typename decltype(get())::first_type;
        static_assert(scalar_item<E> && schema_scope<E, single_scope<T, unqualified>>(),
                      "refql: expected a row-local index key");
        static constexpr auto tree = describe_expression<T, [] { return get().first; }>();
        return {tree, get().second};
    }

    static consteval ast::index_definition definition() requires is_index
    {
        static constexpr auto terms = []<std::size_t... J>(std::index_sequence<J...>) {
            return std::array{term<J>()...};
        }(std::make_index_sequence<std::tuple_size_v<decltype(item().terms)>>{});
        for (std::size_t i = 0; i < terms.size(); ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (terms[i].expression == terms[j].expression) throw "refql: duplicate index term";
        return {item().name.text, terms, predicate_tree(), item().unique_key};
    }
};

template<class T, std::size_t... I>
consteval auto collect_schema(std::index_sequence<I...>)
{
    constexpr auto count = (std::size_t{} + ... + schema_entry<T, I>::is_index);
    std::array<ast::check_constraint, sizeof...(I) - count> checks{};
    std::array<ast::index_definition, count> indexes{};
    std::array<std::string_view, sizeof...(I)> names{};
    std::size_t c = 0, k = 0;
    template for (constexpr auto i : std::array<std::size_t, sizeof...(I)>{I...}) {
        using entry = schema_entry<T, i>;
        names[i] = entry::item().name.text;
        for (std::size_t j = 0; j < i; ++j)
            if (names[i] == names[j]) throw "refql: duplicate schema object name";
        if constexpr (entry::is_index)
            indexes[k++] = entry::definition();
        else
            checks[c++] = {names[i], entry::predicate_tree()};
    }
    return std::pair{checks, indexes};
}

template<class T>
inline constexpr auto schema_objects = collect_schema<T>(
    std::make_index_sequence<std::tuple_size_v<decltype(schema_items<T>())>>{});

} // namespace refql::detail

#endif // REFQL_SCHEMA_DEFINITION_H
