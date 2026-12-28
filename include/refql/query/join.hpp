#ifndef REFQL_JOIN_H
#define REFQL_JOIN_H

#include <optional>

#include <refql/query/source.hpp>

namespace refql::detail {

struct infer_parent {};

template<std::meta::info Member, class Role>
    requires (link_of(Member).has_value())
constexpr auto join_key(field_expression<Member, Role> key) { return key; }

template<std::meta::info Member>
constexpr auto join_key(relationship<Member>) { return field<Member>; }

template<class L, class R, expression_op Op>
constexpr auto join_key(column_comparison<L, R, Op> key) { return key; }

template<class Role, std::meta::info... Members>
constexpr auto join_key(relationship_group_token<Role, Members...> key) { return key; }

template<class L, class R>
constexpr auto join_key(binary_predicate<expression_op::logical_and, L, R> key) { return key; }

// A reverse join may have more than one eligible parent already in scope.
template<class Scope, class Target, class Parent>
consteval std::optional<std::size_t> parent_index()
{
    if constexpr (std::same_as<Parent, infer_parent>) {
        if constexpr (Scope::template accepts<Target, unqualified>())
            return Scope::template source_index<Target, unqualified>();
    } else if constexpr (Scope::template contains<Parent>()) {
        if constexpr (std::same_as<typename Parent::entity_type, Target>)
            return Scope::template index_of<Parent>();
    }
    return {};
}

// The column always names the referencing side. Determine which endpoint
// is new before resolving the other one against the existing scope.
template<class Scope, class Source, class Key, class Parent>
consteval std::optional<join_term> resolve_one(join_kind kind) requires requires { Key::operation; }
{
    using extended = Scope::template append<Source, false>;
    if constexpr (std::same_as<Parent, infer_parent> && predicate_for<Key, extended>) {
        constexpr auto left = projected_column<extended, typename Key::left>();
        constexpr auto right = projected_column<extended, typename Key::right>();
        if constexpr ((left.source_index == Scope::size) != (right.source_index == Scope::size))
            return join_term{kind, right, left, true, Key::operation};
    }
    return {};
}

template<class Scope, class Source, class Key, class Parent>
consteval std::optional<join_term> resolve_one(join_kind kind) requires requires { Key::member; }
{
    using link = relationship<Key::member>;
    using child = typename link::source_type;
    using target = typename link::target_type;
    using role = typename Key::role_type;
    using extended = Scope::template append<Source, false>;
    if constexpr (!extended::template accepts<child, role>()) {
        return {};
    } else {
        constexpr auto from = extended::template source_index<child, role>();
        constexpr column_ref fk{from, link::source_column_index};
        if constexpr (from == Scope::size) {
            // The new source holds the foreign key.
            if (auto to = parent_index<Scope, target, Parent>())
                return join_term{kind, fk, {*to, link::target_column_index}};
        } else if constexpr (std::same_as<typename Source::entity_type, target>
                             && std::same_as<Parent, infer_parent>) {
            return join_term{kind, fk, {Scope::size, link::target_column_index}};
        }
        return {};
    }
}

// Only column comparisons combined with AND may extend an ON clause.
// Each comparison must connect the incoming source to an existing one.
template<class Key>
struct join_parts
{
    static constexpr std::size_t size = 0;
};

template<class L, class R, expression_op Op>
struct join_parts<column_comparison<L, R, Op>>
{
    static constexpr std::size_t size = 1;
};

template<class L, class R>
struct join_parts<binary_predicate<expression_op::logical_and, L, R>>
{
    using left = L;
    using right = R;
    static constexpr std::size_t size = join_parts<L>::size && join_parts<R>::size
        ? join_parts<L>::size + join_parts<R>::size : 0;
};

template<class Scope, class Source, class Key, class Parent>
consteval auto resolve_join(join_kind kind)
{
    using parts = join_parts<Key>;
    if constexpr (requires { Key::group; }) {
        using child = typename Key::source_type;
        using target = typename Key::target_type;
        using role = typename Key::role_type;
        using extended = Scope::template append<Source, false>;
        using result = std::optional<std::array<join_term, Key::group.size>>;
        if constexpr (extended::template accepts<child, role>()) {
            constexpr auto from = extended::template source_index<child, role>();
            std::optional<std::size_t> to;
            if constexpr (from == Scope::size)
                to = parent_index<Scope, target, Parent>();
            else if constexpr (std::same_as<typename Source::entity_type, target>
                               && std::same_as<Parent, infer_parent>)
                to = Scope::size;
            if (to) {
                result terms(std::in_place);
                for (std::size_t i = 0; i < terms->size(); ++i) {
                    auto name = column_name_of(Key::group.links[i].target);
                    auto index = entity_descriptor<target>::position(name);
                    (*terms)[i] = {kind, {from, Key::indices[i]}, {*to, index}, true, expression_op::equal, i != 0};
                }
                return terms;
            }
        }
        return result{};
    } else if constexpr (parts::size > 1) {
        using result = std::optional<std::array<join_term, parts::size>>;
        auto left = resolve_join<Scope, Source, typename parts::left, Parent>(kind);
        auto right = resolve_join<Scope, Source, typename parts::right, Parent>(kind);
        if (!left || !right)
            return result{};
        result terms(std::in_place);
        right->front().continuation = true;
        auto at = std::ranges::copy(*left, terms->begin()).out;
        std::ranges::copy(*right, at);
        return terms;
    } else {
        using result = std::optional<std::array<join_term, 1>>;
        if constexpr (parts::size == 1 || requires { Key::member; }) {
            if (auto one = resolve_one<Scope, Source, Key, Parent>(kind))
                return result(std::array{*one});
        }
        return result{};
    }
}

template<class Scope, class Source, class Key, class Parent>
concept joinable = !Scope::template contains<Source>()
    && requires(Key key) { join_key(key); }
    && (resolve_join<Scope, Source, decltype(join_key(Key{})), Parent>(join_kind::inner).has_value());

template<class Scope, auto... Joins>
struct join_plan
{
    using scope_type = Scope;
    static constexpr bool distinct = false;
    static constexpr auto terms = [] consteval {
        std::array<join_term, (0 + ... + Joins.size())> result{};
        [[maybe_unused]] auto it = result.begin();
        ((it = std::ranges::copy(Joins, it).out), ...);
        return result;
    }();

    template<class Source, auto Join>
    using append = join_plan<typename Scope::template append<Source, Join.front().kind == join_kind::left>,
                             Joins..., Join>;
};

template<class Plan>
struct distinct_plan : Plan
{
    static constexpr bool distinct = true;
    template<class Source, auto Join>
    using append = distinct_plan<typename Plan::template append<Source, Join>>;
};

} // namespace refql::detail

#endif // REFQL_JOIN_H
