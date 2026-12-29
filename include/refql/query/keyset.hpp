#ifndef REFQL_KEYSET_H
#define REFQL_KEYSET_H

#include <refql/query/group.hpp>

namespace refql::detail {

template<class T>
concept keyset_record = reflected_record<T>
    && (entity_descriptor<T>::key_index < entity_descriptor<T>::members.size())
    && ([] consteval {
        template for (constexpr auto i : entity_descriptor<T>::key_columns)
            if constexpr (!std::copy_constructible<member_at<T, i>>)
                return false;
        return true;
    }());

// Both builders use the same order contract. A primary key already in
// the order must be last, otherwise later fields could never break a tie.
template<keyset_record T>
constexpr bool valid_keyset_order(std::span<const sort_term> order)
{
    using entity = entity_descriptor<T>;
    std::array<bool, entity::members.size()> seen{};
    auto remaining = entity::key_columns.size();
    for (auto term : order) {
        auto i = term.column.field_index;
        if (term.related_count || term.column.source_index || term.aggregate != aggregate_kind::none
            || i >= seen.size() || seen[i] || !remaining)
            return false;
        seen[i] = true;
        if (entity::columns[i].primary_key)
            --remaining;
    }
    template for (constexpr auto i : std::views::iota(std::size_t{}, entity::members.size())) {
        if constexpr (!std::copy_constructible<member_at<T, i>>)
            if (seen[i])
                return false;
    }
    return true;
}

// The original ordering is ASC NULLS FIRST or DESC NULLS LAST. Fold
// right-to-left so the continuation has linear size even for many ties:
// strictly later OR (equal AND continuation of the remaining keys).
template<class Predicate, class Field>
Predicate keyset_step(Field field, const typename Field::member_type& value,
                      sort_direction direction, std::optional<Predicate> tail)
{
    const bool ascending = direction == sort_direction::ascending;
    auto compare = [&](const auto& operand) {
        auto later = ascending ? Predicate(field > operand) : Predicate(field < operand);
        if constexpr (is_optional<typename Field::member_type>) {
            if (!ascending)
                later = std::move(later) || Predicate(field.is_null());
        }
        if (!tail)
            return later;
        return std::move(later) || (Predicate(field == operand) && std::move(*tail));
    };
    if constexpr (is_optional<typename Field::member_type>) {
        if (value)
            return compare(*value);
        // Nullable fields always precede the required primary key.
        auto tied = Predicate(field.is_null()) && std::move(*tail);
        if (!ascending)
            return tied;
        return Predicate(field.is_not_null()) || std::move(tied);
    } else {
        return compare(value);
    }
}

// A statically ordered, non-nullable continuation has a fixed expression
// type. Keep it on the ordinary typed path, including the primary-key case.
template<class Query>
consteval bool fixed_continuation()
{
    if constexpr (requires { Query::ordering; }) {
        for (auto order : Query::ordering)
            if (entity_descriptor<typename Query::entity_type>::columns[order.column.field_index].nullable)
                return false;
        return true;
    }
    return false;
}

// One operand per sort field, retained in the same order as the SQL row.
// Scope and order are frozen before this private predicate is constructed.
template<class Query, std::size_t... I>
struct ordered_boundary : predicate_tag
{
    using owner_type = typename Query::entity_type;
    using role_type = typename Query::role_type;
    template<std::size_t N>
    static constexpr auto index = Query::ordering[N].column.field_index;

    template<std::size_t N>
    using field = field_expression<entity_descriptor<owner_type>::members[index<N>], role_type>;
    std::tuple<member_at<owner_type, index<I>>...> values;

    template<class Scope>
    static consteval bool accepts() { return std::same_as<Scope, typename Query::scope_type>; }

    template<class Scope>
    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        constexpr auto op = comparable_order(entity_descriptor<owner_type>::metadata, Query::ordering)
            ? expression_op::after_order : expression_op::after_ranges;
        nodes.push_back({op, {}, slot + 1, sizeof...(I)});
        slot += sizeof...(I);
    }

    void visit(auto& visitor) const
    {
        (visitor(std::type_identity<field<I>>{}, std::get<I>(values)), ...);
    }
};

template<class Query, std::size_t... I>
auto make_boundary(const typename Query::entity_type& last, std::index_sequence<I...>)
{
    using entity = entity_descriptor<typename Query::entity_type>;
    using boundary = ordered_boundary<Query, I...>;
    return boundary{{}, {last.[:entity::members[boundary::template index<I>]:]...}};
}

template<class Query, std::size_t Index = 0>
auto typed_continuation(const typename Query::entity_type& last)
{
    using entity = entity_descriptor<typename Query::entity_type>;
    constexpr auto order = Query::ordering[Index];
    constexpr auto member = entity::members[order.column.field_index];
    constexpr auto field = field_expression<member, typename Query::role_type>{};
    auto later = [&] {
        if constexpr (order.direction == sort_direction::ascending)
            return field > last.[:member:];
        else
            return field < last.[:member:];
    }();
    if constexpr (Index + 1 == Query::ordering.size())
        return later;
    else
        return std::move(later) || ((field == last.[:member:]) && typed_continuation<Query, Index + 1>(last));
}

template<class Query>
auto dynamic_continuation(const Query& query, const typename Query::entity_type& last)
{
    using T = typename Query::entity_type;
    using role = typename Query::role_type;
    using entity = entity_descriptor<T>;
    using predicate = dynamic_predicate<T, role, typename Query::scope_type>;
    auto ordering = query_shape(query).ordering;
    const bool comparable = comparable_order(entity::metadata, ordering);
    if (comparable || indexed_order(entity::metadata, ordering)) {
        predicate result;
        expression_node boundary{comparable ? expression_op::after_order : expression_op::after_ranges, {}, 1};
        result.operands_.reserve(ordering.size());
        for (std::size_t i = 0; i < ordering.size(); ++i) {
            template for (constexpr auto member : entity::members) {
                using field = field_expression<member, role>;
                if constexpr (std::copy_constructible<typename field::member_type>) {
                    if (ordering[i].column.field_index == field::index) {
                        auto& value = last.[:member:];
                        constexpr auto index = std::in_place_index<field::index>;
                        if constexpr (is_optional<typename field::member_type>) {
                            if (value)
                                result.operands_.emplace_back(index, *value);
                            else
                                boundary.nulls |= std::uint32_t{1} << i;
                        } else {
                            result.operands_.emplace_back(index, value);
                        }
                    }
                }
            }
        }
        boundary.operand_count = result.operands_.size();
        result.nodes_.push_back(boundary);
        return result;
    }
    std::optional<predicate> tail;
    for (const auto& order : ordering | std::views::reverse) {
        template for (constexpr auto member : entity::members) {
            using field = field_expression<member, role>;
            if constexpr (std::copy_constructible<typename field::member_type>) {
                if (order.column.field_index == field::index)
                    tail.emplace(keyset_step<predicate>(field{}, last.[:member:], order.direction, std::move(tail)));
            }
        }
    }
    return std::move(*tail);
}

// Freeze the sort and filter for the first page and all continuations.
// Projection and execution still use the ordinary SELECT interfaces.
template<class Query, bool First = true>
class keyset_page : public projectable<typename Query::entity_type, typename Query::role_type,
                                       typename Query::scope_type>
{
    Query query_;

public:
    explicit keyset_page(Query query) : query_(std::move(query)) {}

    [[nodiscard]] select_description description() const & { return query_shape(query_); }
    select_description description() const && = delete;
    [[nodiscard]] auto paging() const { return query_.paging(); }
    void visit(auto& bind) const { query_.visit(bind); }

    [[nodiscard]] auto limit(this auto self, page_integer auto count)
    {
        auto next = std::move(self.query_).limit(count);
        return keyset_page<decltype(next), First>(std::move(next));
    }

    [[nodiscard]] auto after(this auto self, const typename Query::entity_type& last) requires First
    {
        auto predicate = [&] {
            if constexpr (fixed_continuation<Query>()) {
                using entity = entity_descriptor<typename Query::entity_type>;
                if constexpr (comparable_order(entity::metadata, Query::ordering)
                              || indexed_order(entity::metadata, Query::ordering))
                    return make_boundary<Query>(last, std::make_index_sequence<Query::ordering.size()>{});
                else
                    return typed_continuation<Query>(last);
            } else {
                return dynamic_continuation(self.query_, last);
            }
        }();
        auto next = std::move(self.query_).where(std::move(predicate));
        return keyset_page<decltype(next), false>(std::move(next));
    }
};

} // namespace refql::detail

#endif // REFQL_KEYSET_H
