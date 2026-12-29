#ifndef REFQL_SELECT_H
#define REFQL_SELECT_H

#include <array>
#include <cstdint>

#include <refql/query/join.hpp>
#include <refql/query/keyset.hpp>

namespace refql {

namespace detail {

template<class P, class Scope>
consteval auto predicate_nodes()
{
    std::vector<expression_node> nodes;
    std::size_t slot = 0;
    P::template describe<Scope>(nodes, slot);
    return nodes;
}

} // namespace detail

template<reflected_record T, class Role = void, class Plan = detail::join_plan<detail::single_scope<T, Role>>>
class dynamic_select_query;

template<reflected_record T, class P = detail::unfiltered, bool Limit = false,
         bool Offset = false, class Role = void,
         class Plan = detail::join_plan<detail::single_scope<T, Role>>, class... Order>
    requires (std::same_as<P, detail::unfiltered> || detail::predicate_for<P, typename Plan::scope_type>)
          && (detail::order_for<Order, typename Plan::scope_type> && ...)
struct select_query : detail::selectable<T, Role, typename Plan::scope_type>
{
    using scope_type = typename Plan::scope_type;
    [[no_unique_address]] P predicate;
    std::int64_t limit_count = 0;
    std::int64_t offset_count = 0;

    static constexpr auto nodes = std::define_static_array(detail::predicate_nodes<P, scope_type>());
    static constexpr std::array<sort_term, sizeof...(Order)> ordering{Order::template term<scope_type>()...};
    static constexpr select_description description{nodes, ordering, Limit, Offset, {}, scope_type::sources,
                                                     Plan::terms, {}, {}, Plan::distinct};

    [[nodiscard]] auto paging() const { return std::pair{limit_count, offset_count}; }

    template<class Visitor, class Having = detail::unfiltered>
    void visit(Visitor& bind, const Having& having = {}) const
    {
        auto operand = [&](auto, const auto& value) { bind(value); };
        predicate.visit(operand);
        having.visit(operand);
        if constexpr (Limit)
            bind(limit_count);
        if constexpr (Offset)
            bind(offset_count);
    }

private:
    template<join_kind Kind, class Source, class Key, class Parent>
    static constexpr auto add_join(select_query&& self)
    {
        using field = decltype(detail::join_key(Key{}));
        constexpr auto term = *detail::resolve_join<scope_type, Source, field, Parent>(Kind);
        using joined = typename Plan::template append<Source, term>;
        return select_query<T, P, Limit, Offset, Role, joined, Order...>{
            {}, std::move(self.predicate), self.limit_count, self.offset_count};
    }

public:
    template<reflected_record U, class R, class Key, class Parent = detail::infer_parent>
        requires detail::joinable<scope_type, source_token<U, R>, Key, Parent>
    [[nodiscard]] constexpr auto inner_join(this auto self, source_token<U, R>, Key, Parent = {})
    {
        return add_join<join_kind::inner, source_token<U, R>, Key, Parent>(std::move(self));
    }

    template<reflected_record U, class R, class Key, class Parent = detail::infer_parent>
        requires detail::joinable<scope_type, source_token<U, R>, Key, Parent>
    [[nodiscard]] constexpr auto left_join(this auto self, source_token<U, R>, Key, Parent = {})
    {
        return add_join<join_kind::left, source_token<U, R>, Key, Parent>(std::move(self));
    }

    [[nodiscard]] auto distinct(this auto self)
    {
        return select_query<T, P, Limit, Offset, Role, detail::distinct_plan<Plan>, Order...>{
            {}, std::move(self.predicate), self.limit_count, self.offset_count};
    }

    [[nodiscard]] auto dynamic(this auto self)
    {
        return dynamic_select_query<T, Role, Plan>(std::move(self));
    }

    [[nodiscard]] auto where(this auto self, dynamic_predicate<T, Role, scope_type> next)
    {
        return std::move(self).dynamic().where(std::move(next));
    }

    template<detail::predicate Next>
        requires detail::predicate_for<Next, scope_type>
    [[nodiscard]] auto where(this auto self, Next next)
    {
        if constexpr (std::same_as<P, detail::unfiltered>) {
            return select_query<T, Next, Limit, Offset, Role, Plan, Order...>{
                {}, std::move(next), self.limit_count, self.offset_count};
        } else {
            auto combined = std::move(self.predicate) && std::move(next);
            return select_query<T, decltype(combined), Limit, Offset, Role, Plan, Order...>{
                {}, std::move(combined), self.limit_count, self.offset_count};
        }
    }

    template<detail::order_for<scope_type>... Next> requires (sizeof...(Next) > 0)
    [[nodiscard]] auto order_by(this auto self, Next...)
    {
        return select_query<T, P, Limit, Offset, Role, Plan, Order..., Next...>{
            {}, std::move(self.predicate), self.limit_count, self.offset_count};
    }

    template<class... Next>
        requires (detail::relationship_order<Next, scope_type> || ...)
              && ((detail::order_for<Next, scope_type> || detail::relationship_order<Next, scope_type>) && ...)
    [[nodiscard]] auto order_by(this auto self, Next... order)
    {
        return std::move(self).dynamic().order_by(std::move(order)...);
    }

    /// Freeze a deterministic order, appending the ascending primary key if absent.
    [[nodiscard]] auto keyset(this auto self)
        requires (scope_type::size == 1) && (!Offset) && detail::keyset_record<T>
              && (detail::valid_keyset_order<T>(ordering))
    {
        using entity = entity_descriptor<T>;
        constexpr auto missing = [] consteval {
            for (auto i : entity::key_columns)
                if (!std::ranges::any_of(ordering, [i](auto term) { return term.column.field_index == i; }))
                    return i;
            return entity::members.size();
        }();
        if constexpr (missing == entity::members.size())
            return detail::keyset_page(std::move(self));
        else {
            constexpr auto key = field_expression<entity::members[missing], Role>{};
            return std::move(self).order_by(key.ascending()).keyset();
        }
    }

    [[nodiscard]] auto limit(this auto self, detail::page_integer auto count)
    {
        return select_query<T, P, true, Offset, Role, Plan, Order...>{
            {}, std::move(self.predicate), detail::page_count(count), self.offset_count};
    }

    [[nodiscard]] auto offset(this auto self, detail::page_integer auto count)
    {
        return select_query<T, P, Limit, true, Role, Plan, Order...>{
            {}, std::move(self.predicate), self.limit_count, detail::page_count(count)};
    }
};

/// Build a typed SELECT without database I/O. The returned query owns its runtime operands.
template<reflected_record T>
[[nodiscard]] constexpr auto select()
{
    return select_query<T>{};
}

/// Build a typed SELECT without database I/O. The returned query owns its runtime operands.
template<reflected_record T, class Role>
[[nodiscard]] constexpr auto select(source_token<T, Role>)
{
    return select_query<T, detail::unfiltered, false, false, Role>{};
}

} // namespace refql

#endif // REFQL_SELECT_H
