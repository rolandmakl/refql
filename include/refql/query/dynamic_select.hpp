#ifndef REFQL_DYNAMIC_SELECT_H
#define REFQL_DYNAMIC_SELECT_H

#include <refql/query/dynamic_field.hpp>
#include <refql/query/select.hpp>

namespace refql {

namespace detail {

template<class Scope>
struct runtime_join_plan
{
    using scope_type = Scope;
    static constexpr bool distinct = false;
    static constexpr std::array<join_term, Scope::size - 1> terms{};
};

} // namespace detail

template<reflected_record T, class Role, class Plan>
class dynamic_select_query : public detail::selectable<T, Role, typename Plan::scope_type>
{
public:
    using scope_type = typename Plan::scope_type;
    using field_type = typename detail::projectable<T, Role, scope_type>::field_type;
    using predicate_type = dynamic_predicate<T, Role, scope_type>;

private:
    template<reflected_record, class, class> friend class dynamic_select_query;
    std::array<join_term, scope_type::size - 1> joins_ = Plan::terms;

    // Adding a source preserves all existing source indexes. Widen only the
    // outer operand variant, including when a self join repeats a record type.
    template<join_kind Kind, class Source>
    auto extend(join_term term) &&
    {
        using scope = scope_type::template append<Source, Kind == join_kind::left>;
        dynamic_select_query<T, Role, detail::runtime_join_plan<scope>> next;
        std::ranges::copy(joins_, next.joins_.begin());
        next.joins_.back() = term;
        next.distinct_ = distinct_;
        next.ordering_ = std::move(ordering_);
        next.limit_ = limit_;
        next.offset_ = offset_;
        if (predicate_) {
            using target = typename decltype(next)::predicate_type;
            next.predicate_ = target{};
            auto& out = *next.predicate_;
            out.nodes_ = std::move(predicate_->nodes_);
            out.operands_.reserve(predicate_->operands_.size());
            for (auto& value : predicate_->operands_) {
                if constexpr (scope_type::size == 1) {
                    out.operands_.emplace_back(std::in_place_index<0>, std::move(value));
                } else {
                    template for (constexpr auto i : std::views::iota(std::size_t{}, scope_type::size)) {
                        if (i == value.index())
                            out.operands_.emplace_back(std::in_place_index<i>, std::get<i>(std::move(value)));
                    }
                }
            }
        }
        return next;
    }

    template<join_kind Kind, class Source>
    auto runtime_join(Source, std::string_view left, std::string_view right, expression_op op) &&
    {
        using output = result<decltype(std::move(*this).template extend<Kind, Source>({}))>;
        auto lhs = field_type::resolve(left);
        using incoming = dynamic_field<typename Source::entity_type>;
        auto rhs = incoming::resolve(right);
        if (!lhs || !rhs || op > expression_op::greater_equal)
            return output(refql::unexpected(error{-1, -1, "invalid join fields or comparison", "join"}));
        template for (constexpr auto a : scope_type::columns) {
            using L = typename detail::scoped_field<scope_type, a>::type;
            template for (constexpr auto b : entity_descriptor<typename Source::entity_type>::members) {
                using R = field_expression<b>;
                if constexpr (std::same_as<typename L::value_type, typename R::value_type>) {
                    if (lhs->column() == a && rhs->index() == R::index)
                        return output(std::move(*this).template extend<Kind, Source>(
                            {Kind, {scope_type::size, R::index}, a, true, op}));
                }
            }
        }
        return output(refql::unexpected(error{-1, -1, "incompatible join fields", "join"}));
    }

    // Transfer the owned ordering when group_by closes the input query.
    friend struct detail::selectable<T, Role, scope_type>;
    bool distinct_ = Plan::distinct;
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

    template<reflected_record U, class R, class Key, class Parent = detail::infer_parent>
        requires detail::joinable<scope_type, source_token<U, R>, Key, Parent>
    [[nodiscard]] auto inner_join(this auto self, source_token<U, R>, Key, Parent = {})
    {
        using field = decltype(detail::join_key(Key{}));
        constexpr auto term = *detail::resolve_join<scope_type, source_token<U, R>, field, Parent>(join_kind::inner);
        return std::move(self).template extend<join_kind::inner, source_token<U, R>>(term);
    }

    template<reflected_record U, class R> requires (!scope_type::template contains<source_token<U, R>>())
    [[nodiscard]] auto inner_join(this auto self, source_token<U, R> source, std::string_view left,
                                   std::string_view right, expression_op op = expression_op::equal)
    {
        return std::move(self).template runtime_join<join_kind::inner>(source, left, right, op);
    }

    template<reflected_record U, class R, class Key, class Parent = detail::infer_parent>
        requires detail::joinable<scope_type, source_token<U, R>, Key, Parent>
    [[nodiscard]] auto left_join(this auto self, source_token<U, R>, Key, Parent = {})
    {
        using field = decltype(detail::join_key(Key{}));
        constexpr auto term = *detail::resolve_join<scope_type, source_token<U, R>, field, Parent>(join_kind::left);
        return std::move(self).template extend<join_kind::left, source_token<U, R>>(term);
    }

    template<reflected_record U, class R> requires (!scope_type::template contains<source_token<U, R>>())
    [[nodiscard]] auto left_join(this auto self, source_token<U, R> source, std::string_view left,
                                   std::string_view right, expression_op op = expression_op::equal)
    {
        return std::move(self).template runtime_join<join_kind::left>(source, left, right, op);
    }

    decltype(auto) distinct(this auto&& self, bool enabled = true)
    {
        self.distinct_ = enabled;
        return finish(std::forward<decltype(self)>(self));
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
            return refql::unexpected(error{-1, -1, "keyset pagination cannot use OFFSET", "keyset"});
        if (!detail::valid_keyset_order<T>(self.ordering_))
            return refql::unexpected(error{-1, -1, "invalid keyset order", "keyset"});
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
        return {nodes, ordering_, limit_.has_value(), offset_.has_value(), {}, scope_type::sources, joins_, {}, {}, distinct_};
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
