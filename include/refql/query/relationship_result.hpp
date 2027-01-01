#ifndef REFQL_RELATIONSHIP_RESULT_H
#define REFQL_RELATIONSHIP_RESULT_H

#include <refql/query/relationship_path.hpp>

namespace refql {

template<std::size_t Index>
struct component { static constexpr auto index = Index; };

inline constexpr component<0> root{};
template<std::size_t I> inline constexpr component<I + 1> included{};

template<std::meta::info Member, std::size_t I> requires detail::persisted_field<Member>
constexpr auto into(component<I> value)
{
    return detail::assignment<Member, component<I>>{value};
}

namespace detail {

template<class Q>
concept hierarchy_query = requires(Q q) { q.edges; typename Q::mapping; };

struct relationship_interrupted {};

template<class T> struct result_storage;
template<class T> using allocated_result = typename result_storage<T>::type;

template<class T, class Fields>
struct nested_record
{
    struct type;
    consteval {
        std::vector<std::meta::info> fields;
        template for (constexpr auto i : std::views::iota(std::size_t{}, std::tuple_size_v<Fields>)) {
            constexpr auto member = record_descriptor<T>::members[i];
            using value = std::tuple_element_t<i, Fields>;
            fields.push_back(std::meta::data_member_spec(^^value, {.name = std::meta::identifier_of(member)}));
        }
        std::meta::define_aggregate(^^type, fields);
    }
};

template<class T> struct result_storage { using type = pmr_field_t<T>; };
template<class T> struct result_storage<std::optional<T>> { using type = std::optional<allocated_result<T>>; };
template<class T> struct result_storage<std::vector<T>> { using type = std::pmr::vector<allocated_result<T>>; };
template<class... T> struct result_storage<std::tuple<T...>> { using type = std::tuple<allocated_result<T>...>; };
template<class T, class Scope> struct result_storage<dynamic_row<T, Scope>>
{
    using type = dynamic_row<T, Scope, cell_storage<Scope>>;
};

template<class T, std::size_t I>
using result_member = [:std::meta::type_of(record_descriptor<T>::members[I]):];

template<reflected_record T> requires std::is_aggregate_v<T> && (!hierarchy_query<T>)
struct result_storage<T>
{
    static auto layout()
    {
        return []<std::size_t... I>(std::index_sequence<I...>) {
            using fields = std::tuple<allocated_result<result_member<T, I>>...>;
            using shallow = std::tuple<pmr_field_t<result_member<T, I>>...>;
            if constexpr (std::same_as<fields, shallow>)
                return std::type_identity<pmr::record<T>>{};
            else
                return std::type_identity<typename nested_record<T, fields>::type>{};
        }(std::make_index_sequence<record_descriptor<T>::members.size()>{});
    }
    using type = typename decltype(layout())::type;
};

template<class Edge>
using related_output = std::conditional_t<Edge::single, std::optional<typename Edge::query_type::row_type>,
                                         std::vector<typename Edge::query_type::row_type>>;

template<class R, class... Bindings>
struct hierarchy_mapping
{
    template<class Tuple> using result_type = R;

    template<std::size_t I, class Tuple>
    static decltype(auto) extract(Tuple&& parts)
    {
        if constexpr (!sizeof...(Bindings)) {
            return std::get<I>(std::move(parts));
        } else {
            using bindings = std::tuple<Bindings...>;
            constexpr auto slot = [] consteval {
                constexpr std::array fields{Bindings::member...};
                return std::ranges::find(fields, record_descriptor<R>::members[I]) - fields.begin();
            }();
            static_assert(slot < sizeof...(Bindings), "missing result binding");
            using item = typename std::tuple_element_t<slot, bindings>::item;
            if constexpr (typed_field<item>) {
                using parent = std::tuple_element_t<0, std::remove_reference_t<Tuple>>;
                if constexpr (std::same_as<parent, typename item::owner_type>) {
                    return std::move(std::get<0>(parts).[:item::member:]);
                } else {
                    constexpr auto field = record_descriptor<parent>::members[item::index];
                    return std::move(std::get<0>(parts).[:field:]);
                }
            } else {
                return std::get<item::index>(std::move(parts));
            }
        }
    }

    template<class Tuple>
    static consteval bool valid()
    {
        constexpr auto fields = record_descriptor<R>::members;
        if constexpr (!sizeof...(Bindings)) {
            static_assert(fields.size() == std::tuple_size_v<Tuple>);
        } else {
            static_assert(fields.size() == sizeof...(Bindings));
            constexpr std::array targets{Bindings::member...};
            for (auto target : targets)
                if (std::ranges::count(targets, target) != 1) return false;
            std::array<bool, std::tuple_size_v<Tuple>> used{};
            bool flattened = false;
            template for (constexpr auto n : std::views::iota(std::size_t{}, sizeof...(Bindings))) {
                using B = std::tuple_element_t<n, std::tuple<Bindings...>>;
                using item = typename B::item;
                if constexpr (typed_field<item>) {
                    static_assert(std::same_as<typename item::owner_type, std::tuple_element_t<0, Tuple>>);
                    if ((0 + ... + int(std::same_as<item, typename Bindings::item>)) > 1)
                        return false;
                    flattened = true;
                } else {
                    static_assert(item::index < std::tuple_size_v<Tuple>);
                    if (used[item::index]) return false;
                    used[item::index] = true;
                }
            }
            if (flattened == used[0]) return false;
            used[0] = true;
            if (std::ranges::contains(used, false)) return false;
        }
        template for (constexpr auto i : std::views::iota(std::size_t{}, fields.size())) {
            using expected_type = [:std::meta::type_of(fields[i]):];
            if constexpr (!std::same_as<expected_type, std::remove_cvref_t<decltype(extract<i>(std::declval<Tuple>()))>>)
                return false;
        }
        return true;
    }

    // Use the decoder's actual types. In particular a domain codec may
    // own an aggregate which must remain a single value.
    template<class Tuple>
    static auto allocated()
    {
        return []<std::size_t... I>(std::index_sequence<I...>) {
            using fields = std::tuple<std::remove_cvref_t<decltype(extract<I>(std::declval<Tuple>()))>...>;
            using shallow = std::tuple<pmr_field_t<result_member<R, I>>...>;
            if constexpr (std::same_as<fields, shallow>)
                return std::type_identity<pmr::record<R>>{};
            else
                return std::type_identity<typename nested_record<R, fields>::type>{};
        }(std::make_index_sequence<record_descriptor<R>::members.size()>{});
    }

    template<class Output>
    static Output assemble(auto&& parts)
    {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return Output{extract<I>(std::move(parts))...};
        }(std::make_index_sequence<record_descriptor<R>::members.size()>{});
    }
};

struct tuple_output
{
    template<class T> using result_type = T;
    template<class T> static auto allocated() { return std::type_identity<T>{}; }
    template<class Output> static Output assemble(auto&& parts) { return std::move(parts); }
};

template<class Base, class Mapping, class... Edges>
struct hierarchy
{
    using entity_type = typename Base::entity_type;
    using components = std::tuple<typename Base::row_type, related_output<Edges>...>;
    using row_type = typename Mapping::template result_type<components>;
    using mapping = Mapping;
    using interruption = relationship_interrupted;
    Base base;
    std::tuple<Edges...> edges;

    auto include(this auto self, auto next) requires std::same_as<Mapping, tuple_output>
    {
        auto edge = directed<entity_type>(std::move(next));
        return hierarchy<Base, Mapping, Edges..., decltype(edge)>{std::move(self.base),
            std::tuple_cat(std::move(self.edges), std::tuple{std::move(edge)})};
    }

    template<reflected_record R, class... Bindings> requires std::same_as<Mapping, tuple_output>
    auto project(this auto self, Bindings...)
    {
        using output = hierarchy_mapping<R, Bindings...>;
        static_assert(output::template valid<components>(), "incompatible relationship projection");
        return hierarchy<Base, output, Edges...>{std::move(self.base), std::move(self.edges)};
    }
};

template<class Base, class Edge>
auto include_query(Base base, Edge next)
{
    auto edge = directed<typename Base::entity_type>(std::move(next));
    return hierarchy<Base, tuple_output, decltype(edge)>{std::move(base), {std::move(edge)}};
}

} // namespace detail

namespace pmr {

template<class T>
using result_t = detail::allocated_result<T>;

} // namespace pmr

template<class T>
using pmr_result_t = pmr::result_t<T>;

} // namespace refql

#endif // REFQL_RELATIONSHIP_RESULT_H
