#ifndef REFQL_DYNAMIC_SELECT_H
#define REFQL_DYNAMIC_SELECT_H

#include <refql/query/dynamic_field.hpp>
#include <refql/query/select.hpp>

namespace refql {

template<reflected_record T, class Role, class Plan>
class dynamic_select_query : public detail::selectable<T, Role, typename Plan::scope_type>
{
public:
    using scope_type = typename Plan::scope_type;
    using field_type = typename detail::projectable<T, Role, scope_type>::field_type;
    using predicate_type = dynamic_predicate<T, Role, scope_type>;

private:
    // Transfer the owned ordering when group_by closes the input query.
    friend struct detail::selectable<T, Role, scope_type>;
    std::optional<predicate_type> predicate_;
    std::vector<sort_term> ordering_;
    std::optional<std::int64_t> limit_;
    std::optional<std::int64_t> offset_;

    static sort_term sort(typename field_type::ordering order) { return order.term(); }
    template<detail::order_for<scope_type> Order>
    static sort_term sort(Order) { return Order::template term<scope_type>(); }

    // Mutate named builders in place. Chaining on a temporary returns an owner.
    static decltype(auto) finish(auto&& self)
    {
        if constexpr (std::is_lvalue_reference_v<decltype(self)>)
            return (self);
        else
            return dynamic_select_query(std::move(self));
    }

public:
    dynamic_select_query() = default;

    template<class P, bool Limit, bool Offset, class... Order>
    explicit dynamic_select_query(select_query<T, P, Limit, Offset, Role, Plan, Order...> source)
        : ordering_(source.ordering.begin(), source.ordering.end())
    {
        if constexpr (!std::same_as<P, detail::unfiltered>)
            predicate_.emplace(std::move(source.predicate));
        if constexpr (Limit)
            limit_ = source.limit_count;
        if constexpr (Offset)
            offset_ = source.offset_count;
    }

    decltype(auto) where(this auto&& self, predicate_type predicate)
    {
        if (self.predicate_)
            self.predicate_->append(std::move(predicate), expression_op::logical_and);
        else
            self.predicate_.emplace(std::move(predicate));
        return finish(std::forward<decltype(self)>(self));
    }

    template<class... Order>
        requires (sizeof...(Order) > 0) && ((detail::order_for<Order, scope_type>
            || std::same_as<Order, typename field_type::ordering>) && ...)
    decltype(auto) order_by(this auto&& self, Order... order)
    {
        self.ordering_.append_range(std::array{sort(order)...});
        return finish(std::forward<decltype(self)>(self));
    }

    /// Check runtime ordering before constructing the first keyset page.
    [[nodiscard]] auto keyset(this auto self) -> result<detail::keyset_page<dynamic_select_query>>
        requires (scope_type::size == 1) && detail::keyset_record<T>
    {
        if (self.offset_)
            return std::unexpected(error{-1, -1, "keyset pagination cannot use OFFSET", "keyset"});
        if (!detail::valid_keyset_order<T>(self.ordering_))
            return std::unexpected(error{-1, -1, "invalid keyset order", "keyset"});
        constexpr auto key = entity_descriptor<T>::key_index;
        if (self.ordering_.empty() || self.ordering_.back().column.field_index != key)
            self.ordering_.push_back({{0, key}, sort_direction::ascending});
        return detail::keyset_page(std::move(self));
    }

    decltype(auto) limit(this auto&& self, detail::page_integer auto count)
    {
        self.limit_ = detail::page_count(count);
        return finish(std::forward<decltype(self)>(self));
    }

    decltype(auto) offset(this auto&& self, detail::page_integer auto count)
    {
        self.offset_ = detail::page_count(count);
        return finish(std::forward<decltype(self)>(self));
    }

    [[nodiscard]] select_description description() const &
    {
        std::span<const expression_node> nodes;
        if (predicate_)
            nodes = predicate_->nodes_;
        return {nodes, ordering_, limit_.has_value(), offset_.has_value(), {}, scope_type::sources, Plan::terms};
    }

    select_description description() const && = delete;

    [[nodiscard]] auto limit_count() const { return limit_; }
    [[nodiscard]] auto offset_count() const { return offset_; }

    [[nodiscard]] auto paging() const { return std::pair{limit_.value_or(0), offset_.value_or(0)}; }

    template<class Visitor, class Having = detail::unfiltered>
    void visit(Visitor& bind, const Having& having = {}) const
    {
        auto operand = [&](auto, const auto& value) { bind(value); };
        if (predicate_)
            predicate_->visit(operand);
        having.visit(operand);
        if (limit_)
            bind(*limit_);
        if (offset_)
            bind(*offset_);
    }
};

/// Build a mutable query without I/O. Resolve runtime field names in its current source scope.
template<reflected_record T>
[[nodiscard]] auto dynamic_select()
{
    return dynamic_select_query<T>{};
}

/// Build a mutable query without I/O. Resolve runtime field names in its current source scope.
template<reflected_record T, class Role>
[[nodiscard]] auto dynamic_select(source_token<T, Role>)
{
    return dynamic_select_query<T, Role>{};
}

} // namespace refql

#endif // REFQL_DYNAMIC_SELECT_H
