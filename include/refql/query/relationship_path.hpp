#ifndef REFQL_RELATIONSHIP_PATH_H
#define REFQL_RELATIONSHIP_PATH_H

#include <refql/pmr.hpp>

namespace refql {

namespace detail {

inline auto relation_error(std::string message)
{
    return refql::unexpected(error{-1, -1, std::move(message), "include"});
}

// A reflected path holds only static positions. Runtime lookup returns one
// of these exact paths and cannot introduce arbitrary comparison columns.
struct link_part
{
    std::size_t local;
    std::size_t target;
    constexpr bool operator==(const link_part&) const = default;
};

template<class T, class U>
struct resolved_link
{
    using source_type = T;
    using target_type = U;
    std::span<const link_part> parts;
};

template<class Link>
consteval auto path_for()
{
    using T = typename Link::source_type;
    using U = typename Link::target_type;
    std::vector<link_part> parts;
    if constexpr (requires { Link::group; }) {
        for (std::size_t i = 0; i < Link::indices.size(); ++i)
            parts.push_back({Link::indices[i], entity_descriptor<U>::position(column_name_of(Link::group.links[i].target))});
    } else {
        parts.push_back({Link::source_column_index, Link::target_column_index});
    }
    return resolved_link<T, U>{std::define_static_array(parts)};
}

template<class T, class U>
constexpr auto path(resolved_link<T, U> value) { return value; }

template<class Link>
constexpr auto path(Link) { return path_for<Link>(); }

template<std::meta::info Member, class Role>
constexpr auto path(field_expression<Member, Role>) { return path_for<relationship<Member>>(); }

template<class T, std::size_t I>
consteval auto composite_link()
{
    constexpr auto columns = entity_descriptor<T>::relationships[I].columns;
    return []<std::size_t... N>(std::index_sequence<N...>) {
        return relationship_of<entity_descriptor<T>::members[entity_descriptor<T>::relationships[I].columns[N]]...>;
    }(std::make_index_sequence<columns.size()>{});
}

template<class T>
consteval auto links_of()
{
    using entity = entity_descriptor<T>;
    auto scalar = []<std::meta::info F>() {
        if constexpr (link_of(F).has_value())
            return std::tuple{relationship_of<F>};
        else
            return std::tuple{};
    };
    return [&]<std::size_t... I, std::size_t... J>(std::index_sequence<I...>, std::index_sequence<J...>) {
        return std::tuple_cat(scalar.template operator()<entity::members[I]>()...,
                              std::tuple{composite_link<T, J>()...});
    }(std::make_index_sequence<entity::members.size()>{}, std::make_index_sequence<entity::relationships.size()>{});
}

template<class T, class U>
result<resolved_link<T, U>> resolve_link(std::span<const std::string_view> names)
{
    std::optional<resolved_link<T, U>> found;
    auto match = [&]<class L>(L) {
        if constexpr (std::same_as<typename L::target_type, U>) {
            constexpr auto candidate = path_for<L>();
            if (std::ranges::equal(candidate.parts, names, {}, [](link_part part) {
                return entity_descriptor<T>::names[part.local];
            }))
                found = candidate;
        }
    };
    std::apply([&](auto... links) { (match(links), ...); }, links_of<T>());
    if (!found)
        return relation_error("unknown or incomplete relationship");
    return *found;
}

template<class Parent, class Match, bool One, bool Through, class Query>
struct inclusion
{
    using parent = Parent;
    using match_type = Match;
    using query_type = Query;
    static constexpr bool single = One;
    static constexpr bool junction = Through;
    std::span<const link_part> parts;
    Query query;

    template<class Q>
    auto with(Q next) const
    {
        return inclusion<Parent, Match, One, Through, Q>{parts, std::move(next)};
    }

    auto dynamic(this auto self) { return self.with(std::move(self.query).dynamic()); }
    auto where(this auto self, auto predicate) { return self.with(std::move(self.query).where(std::move(predicate))); }
    auto where_has(this auto self, auto edge) { return self.with(std::move(self.query).where_has(std::move(edge))); }
    auto where_missing(this auto self, auto edge) { return self.with(std::move(self.query).where_missing(std::move(edge))); }
    auto order_by(this auto self, auto term) { return self.with(std::move(self.query).order_by(term)); }
    auto limit(this auto self, page_integer auto n) { return self.with(std::move(self.query).limit(n)); }
    auto offset(this auto self, page_integer auto n) { return self.with(std::move(self.query).offset(n)); }
    auto include(this auto self, auto edge)
    {
        if constexpr (Through && !requires { self.query.edges; })
            return self.with(include_query(std::move(self.query), std::move(edge)));
        else
            return self.with(std::move(self.query).include(std::move(edge)));
    }

    static auto resolve(auto... args) { return Query::resolve(args...); }
    template<class V>
    static auto resolve_as(auto... args) { return Query::template resolve_as<V>(args...); }

    template<class R = void, class... Items>
    auto project(this auto self, Items... items)
    {
        if constexpr (!std::is_void_v<R>) {
            return self.with(std::move(self.query).template project<R>(std::move(items)...));
        } else {
            auto projected = std::move(self.query).project(std::move(items)...);
            if constexpr (requires { projected.error(); })
                return std::move(projected).transform([&](auto&& q) { return self.with(std::move(q)); });
            else
                return self.with(std::move(projected));
        }
    }
};

template<class J> struct inferred_junction {};

} // namespace detail

template<class Child, class Parent>
[[nodiscard]] auto resolve_relationship(std::string_view name)
{
    return detail::resolve_link<Child, Parent>({&name, 1});
}

template<class Child, class Parent>
[[nodiscard]] auto resolve_relationship(std::initializer_list<std::string_view> names)
{
    return detail::resolve_link<Child, Parent>(names);
}

template<class Link, class Q>
[[nodiscard]] constexpr auto to_many(Link link, Q query)
{
    auto path = detail::path(link);
    using child = typename decltype(path)::source_type;
    static_assert(std::same_as<typename Q::entity_type, child>);
    return detail::inclusion<typename decltype(path)::target_type, child, false, false, Q>{path.parts, std::move(query)};
}

template<class Link>
[[nodiscard]] constexpr auto to_many(Link link)
{
    return to_many(link, select<typename decltype(detail::path(link))::source_type>());
}

template<class Link, class Q>
[[nodiscard]] constexpr auto to_one(Link link, Q query)
{
    auto path = detail::path(link);
    using target = typename decltype(path)::target_type;
    static_assert(std::same_as<typename Q::entity_type, target>);
    return detail::inclusion<typename decltype(path)::source_type, target, true, false, Q>{path.parts, std::move(query)};
}

template<class Link>
[[nodiscard]] constexpr auto to_one(Link link)
{
    return to_one(link, select<typename decltype(detail::path(link))::target_type>());
}

template<class In, class Out> requires std::same_as<typename In::source_type, typename Out::source_type>
[[nodiscard]] constexpr auto through_keys(In incoming, Out outgoing)
{
    using J = typename In::source_type;
    using P = typename In::target_type;
    using D = typename Out::target_type;
    static_assert(!std::same_as<In, Out>, "junction endpoints must be distinct");
    auto query = select<D>().inner_join(source<J>, outgoing);
    return detail::inclusion<P, J, false, true, decltype(query)>{detail::path(incoming).parts, std::move(query)};
}

template<class J, class P, class D>
[[nodiscard]] auto through_keys(detail::resolved_link<J, P> incoming, detail::resolved_link<J, D> outgoing)
{
    std::vector<join_condition> terms;
    for (auto part : outgoing.parts)
        terms.push_back({entity_descriptor<D>::names[part.target], entity_descriptor<J>::names[part.local]});
    auto joined = dynamic_select<D>().inner_join(source<J>, terms);
    using edge = detail::inclusion<P, J, false, true, typename decltype(joined)::value_type>;
    if (!joined || std::ranges::equal(incoming.parts, outgoing.parts))
        return result<edge>{detail::relation_error("invalid junction endpoints")};
    return result<edge>{edge{incoming.parts, std::move(*joined)}};
}

template<std::meta::info First, std::meta::info... Rest>
inline constexpr auto through = [] {
    if constexpr (sizeof...(Rest) == 0) {
        static_assert(std::meta::is_type(First));
        using J = [:First:];
        return detail::inferred_junction<J>{};
    } else {
        static_assert(sizeof...(Rest) == 1);
        return through_keys(relationship_of<First>, relationship_of<Rest...>);
    }
}();

namespace detail {

template<class Parent, class Edge>
auto directed(Edge edge)
{
    static_assert(std::same_as<typename Edge::parent, Parent>, "relationship does not start at this root");
    return edge;
}

template<class Parent, class J>
auto directed(inferred_junction<J>)
{
    constexpr auto links = links_of<J>();
    static_assert(std::tuple_size_v<decltype(links)> == 2, "specify both junction endpoints");
    constexpr bool a = std::same_as<typename std::tuple_element_t<0, decltype(links)>::target_type, Parent>;
    constexpr bool b = std::same_as<typename std::tuple_element_t<1, decltype(links)>::target_type, Parent>;
    static_assert(a != b, "ambiguous junction direction");
    return through_keys(std::get<!a>(links), std::get<a>(links));
}

} // namespace detail
} // namespace refql

#endif // REFQL_RELATIONSHIP_PATH_H
