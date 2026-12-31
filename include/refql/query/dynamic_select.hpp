#ifndef REFQL_DYNAMIC_SELECT_H
#define REFQL_DYNAMIC_SELECT_H

#include <refql/query/dynamic_field.hpp>
#include <refql/query/select.hpp>

namespace refql {

struct join_condition
{
    std::string_view left;
    std::string_view right;
    expression_op comparison = expression_op::equal;
};

namespace detail {

template<class Scope>
struct runtime_join_plan
{
    using scope_type = Scope;
    static constexpr bool distinct = false;
    static constexpr std::array<join_term, 0> terms{};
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
    using join_allocator = sql::ast::detail::node_allocator<join_term>;
    std::vector<join_term, join_allocator> joins_{std::from_range, Plan::terms};

    // Adding a source preserves all existing source indexes. Widen only the
    // outer operand variant, including when a self join repeats a record type.
    template<join_kind Kind, class Source>
    auto extend(std::span<const join_term> terms) &&
    {
        using scope = scope_type::template append<Source, Kind == join_kind::left>;
        dynamic_select_query<T, Role, detail::runtime_join_plan<scope>> next;
        next.joins_ = std::move(joins_);
        next.joins_.append_range(terms);
        next.distinct_ = distinct_;
        next.ordering_ = std::move(ordering_);
        next.counts_ = std::move(counts_);
        next.limit_ = limit_;
        next.offset_ = offset_;
        if (predicate_) {
            using target = typename decltype(next)::predicate_type;
            next.predicate_ = target{};
            auto& out = *next.predicate_;
            out.nodes_ = std::move(predicate_->nodes_);
            out.related_ = std::move(predicate_->related_);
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

    template<class Source>
    static result<join_term> resolve_condition(join_kind kind, const field_type& lhs,
                                               const dynamic_field<typename Source::entity_type>& rhs,
                                               expression_op op)
    {
        if (op < expression_op::equal || op > expression_op::greater_equal)
            return refql::unexpected(error{-1, -1, "invalid join comparison", "join"});
        template for (constexpr auto a : scope_type::columns) {
            using L = typename detail::scoped_field<scope_type, a>::type;
            template for (constexpr auto b : entity_descriptor<typename Source::entity_type>::members) {
                using R = field_expression<b>;
                if constexpr (std::same_as<typename L::value_type, typename R::value_type>) {
                    if (lhs.column() == a && rhs.index() == R::index)
                        return join_term{kind, {scope_type::size, R::index}, a, true, op};
                }
            }
        }
        return refql::unexpected(error{-1, -1, "incompatible join fields", "join"});
    }

    template<class Source>
    static result<join_term> resolve_condition(join_kind kind, const join_condition& condition)
    {
        auto lhs = field_type::resolve(condition.left);
        auto rhs = dynamic_field<typename Source::entity_type>::resolve(condition.right);
        if (!lhs || !rhs)
            return refql::unexpected(error{-1, -1, "invalid join fields", "join"});
        return resolve_condition<Source>(kind, *lhs, *rhs, condition.comparison);
    }

    template<class Source>
    static result<join_term> resolve_condition(join_kind kind,
        const std::pair<field_type, dynamic_field<typename Source::entity_type>>& fields)
    {
        return resolve_condition<Source>(kind, fields.first, fields.second, expression_op::equal);
    }

    template<join_kind Kind, class Source, class Range>
    auto runtime_join(Source, Range&& conditions) &&
    {
        using output = result<decltype(std::move(*this).template extend<Kind, Source>({}))>;
        std::vector<join_term> terms;
        for (const auto& condition : conditions) {
            auto term = resolve_condition<Source>(Kind, condition);
            if (!term)
                return output(refql::unexpected(std::move(term.error())));
            term->continuation = !terms.empty();
            terms.push_back(*term);
        }
        if (terms.empty())
            return output(refql::unexpected(error{-1, -1, "empty join", "join"}));
        return output(std::move(*this).template extend<Kind, Source>(terms));
    }

    // Transfer the owned ordering when group_by closes the input query.
    friend struct detail::selectable<T, Role, scope_type>;
    bool distinct_ = Plan::distinct;
    std::optional<predicate_type> predicate_;
    std::vector<sort_term> ordering_;
    detail::relationship_bindings counts_;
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
    explicit dynamic_select_query(std::pmr::memory_resource& resource)
        : joins_(std::from_range, Plan::terms, join_allocator(&resource)) {}

    [[nodiscard]] auto tree_resource() const noexcept { return joins_.get_allocator().resource; }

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
        return std::move(self).template runtime_join<join_kind::inner>(source,
            std::array{join_condition{left, right, op}});
    }

    template<reflected_record U, class R, std::ranges::input_range Range>
        requires (!scope_type::template contains<source_token<U, R>>())
            && (std::same_as<std::ranges::range_value_t<Range>, join_condition>
                || std::same_as<std::ranges::range_value_t<Range>, std::pair<field_type, dynamic_field<U>>>)
    [[nodiscard]] auto inner_join(this auto self, source_token<U, R> source, Range&& conditions)
    {
        return std::move(self).template runtime_join<join_kind::inner>(source, std::forward<Range>(conditions));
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
        return std::move(self).template runtime_join<join_kind::left>(source,
            std::array{join_condition{left, right, op}});
    }

    template<reflected_record U, class R, std::ranges::input_range Range>
        requires (!scope_type::template contains<source_token<U, R>>())
            && (std::same_as<std::ranges::range_value_t<Range>, join_condition>
                || std::same_as<std::ranges::range_value_t<Range>, std::pair<field_type, dynamic_field<U>>>)
    [[nodiscard]] auto left_join(this auto self, source_token<U, R> source, Range&& conditions)
    {
        return std::move(self).template runtime_join<join_kind::left>(source, std::forward<Range>(conditions));
    }

    [[nodiscard]] auto dynamic(this auto self) { return self; }

    decltype(auto) distinct(this auto&& self, bool enabled = true)
    {
        self.distinct_ = enabled;
        return finish(std::forward<decltype(self)>(self));
    }

    decltype(auto) where(this auto&& self, predicate_type predicate)
    {
        if (self.predicate_)
            self.predicate_->append(std::move(predicate), expression_op::logical_and);
        else {
            if (auto* resource = self.tree_resource(); resource && predicate.nodes_.resource() != resource) {
                predicate_tree owned(*resource);
                owned.assign_range(predicate.nodes_);
                predicate.nodes_ = std::move(owned);
            }
            self.predicate_.emplace(std::move(predicate));
        }
        return finish(std::forward<decltype(self)>(self));
    }

    template<class... Order>
        requires (sizeof...(Order) > 0) && ((detail::order_for<Order, scope_type>
            || detail::stored_order<Order, scope_type>
            || std::same_as<Order, typename field_type::ordering>) && ...)
    decltype(auto) order_by(this auto&& self, Order... order)
    {
        if constexpr (sizeof...(Order) > 1)
            self.ordering_.reserve(self.ordering_.size() + sizeof...(Order));
        auto add = [&]<class O>(O& value) {
            if constexpr (detail::expression_order<O, scope_type>) {
                self.ordering_.push_back({.column = {}, .direction = value.direction, .related_count = true});
                self.counts_.append(detail::bind_scalar<scope_type>(value.value));
            } else if constexpr (detail::relationship_order<O, scope_type>) {
                constexpr auto source = scope_type::template source_index<typename O::parent_type, detail::unqualified>();
                self.ordering_.push_back({.column = {source, 0}, .direction = value.direction, .related_count = true});
                self.counts_.append(std::move(value.relation));
            } else {
                self.ordering_.push_back(sort(value));
            }
        };
        (add(order), ...);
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
        for (auto key : entity_descriptor<T>::key_columns)
            if (!std::ranges::any_of(self.ordering_, [key](auto term) { return term.column.field_index == key; }))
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
        select_description d{nodes, ordering_, limit_.has_value(), offset_.has_value(), {}, scope_type::sources,
                             joins_, {}, {}, distinct_};
        if (predicate_)
            d.relationships = predicate_->related_.shapes;
        d.ordered_counts = counts_.shapes;
        return d;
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
            predicate_->visit_bound(operand);
        having.visit(operand);
        for (const auto& value : counts_.values) bind(value);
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

/// Borrow an arena for join, predicate and computed projection nodes.
/// The resource must outlive the query and any copies or queued executions.
template<reflected_record T>
[[nodiscard]] auto dynamic_select(std::pmr::memory_resource& resource)
{
    return dynamic_select_query<T>{resource};
}

template<reflected_record T, class Role>
[[nodiscard]] auto dynamic_select(source_token<T, Role>, std::pmr::memory_resource& resource)
{
    return dynamic_select_query<T, Role>{resource};
}

} // namespace refql

#endif // REFQL_DYNAMIC_SELECT_H
