#ifndef REFQL_GROUP_H
#define REFQL_GROUP_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include <refql/query/dynamic_group.hpp>
#include <refql/query/group_value.hpp>

namespace refql {

namespace detail {

struct unfiltered
{
    template<class Scope>
    static constexpr void describe(predicate_tree&, std::size_t&) {}
    template<class Visitor>
    void visit(Visitor&) const {}
};

template<class Order, class Scope>
concept order_for = requires { { Order::template term<Scope>() } -> std::same_as<sort_term>; };

template<class I>
concept page_integer = std::integral<I> && !std::same_as<I, bool>;

// Invalid counts survive construction as an error marker. Execution checks
// them before dispatch, so SQLite's negative-limit convention cannot leak in.
template<page_integer I>
constexpr std::int64_t page_count(I n)
{
    if constexpr (std::signed_integral<I>) {
        if (n < 0)
            return -1;
    }
    if constexpr (std::numeric_limits<I>::digits > std::numeric_limits<std::int64_t>::digits) {
        if (n > std::numeric_limits<std::int64_t>::max())
            return -1;
    }
    return static_cast<std::int64_t>(n);
}

template<class Scope>
struct group_clauses : Scope
{
    using input_scope = Scope;
    std::vector<relationship_condition> tests;
    relationship_bindings orders;
};

template<class Scope, class... Keys>
struct group_scope : group_clauses<Scope>
{
    static constexpr bool expressions = (computed<Keys> || ...);
    template<class Item> static constexpr bool key_type = (std::same_as<Keys, Item> || ...);
    [[no_unique_address]] std::conditional_t<expressions, computed_keys, no_operand> keys;
    static constexpr auto grouping = [] {
        std::size_t next = 0;
        auto get = [&]<class K>() -> column_ref {
            if constexpr (computed<K>) return {std::dynamic_extent, next++};
            else return projected_column<Scope, K>();
        };
        return std::array{get.template operator()<Keys>()...};
    }();

    static consteval bool is_key(column_ref column)
    {
        return std::ranges::contains(grouping, column);
    }
};

// A group with runtime keys still carries the original source scope.
template<class Scope>
struct group_scope<Scope> : group_clauses<Scope>
{
    static constexpr bool expressions = false;
    std::vector<column_ref> grouping;
};

struct scalar_having
{
    std::vector<relationship_parameter> values;
    void visit(auto& visitor) const
    {
        for (const auto& value : values) visitor(std::type_identity<void>{}, value);
    }
};

template<class Group, class Filter>
struct group_parameters
{
    const Group& group;
    const Filter& filter;
    void visit(auto& visitor) const
    {
        auto emit = [&](const auto& bindings) {
            for (const auto& v : bindings.values) visitor(std::type_identity<void>{}, v);
        };
        if constexpr (Group::expressions) emit(group.keys.bindings);
        if constexpr (requires { filter.visit_bound(visitor); }) filter.visit_bound(visitor);
        else filter.visit(visitor);
        emit(group.orders);
    }
};

template<class Left, class Right>
struct having_filters
{
    Left left;
    Right right;

    template<class Visitor>
    void visit(Visitor& visitor) const
    {
        auto emit = [&](const auto& test) {
            if constexpr (requires { test.visit_bound(visitor); }) test.visit_bound(visitor);
            else test.visit(visitor);
        };
        emit(left);
        emit(right);
    }
};

template<class Query, class Group>
consteval bool grouped_ordering()
{
    // Dynamic ordering is checked at dispatch.
    if constexpr (requires { Query::ordering; })
        for (auto order : Query::ordering)
            if (!Group::is_key(order.column))
                return false;
    return true;
}

template<class Query>
select_description query_shape(const Query& query)
{
    if constexpr (requires { query.description(); })
        return query.description();
    else
        return query.description;
}

} // namespace detail

// Grouping closes the input query. Only an explicit projection
// determines the result, even if the scope has just one source.
template<class Base, class Group, class Having = detail::unfiltered>
class grouped_query : public detail::typed_projectable<typename Base::entity_type, Group>
{
    using input_scope = typename Base::scope_type;
    using runtime_predicate = dynamic_predicate<typename Base::entity_type, typename Base::role_type, input_scope>;
    using runtime_order = typename Base::field_type::ordering;
    static constexpr bool runtime_keys = !detail::static_grouped_scope<Group>;

    Base base_;
    [[no_unique_address]] Group group_;
    [[no_unique_address]] Having filter_;
    std::vector<sort_term> ordering_;
    predicate_tree having_nodes_;
    std::size_t filter_slots_ = 0;

    static sort_term sort(runtime_order order) { return order.term(); }
    template<detail::order_for<Group> Order>
    static sort_term sort(Order) { return Order::template term<Group>(); }

    template<class Next>
    auto append_filter(Next next) &&
    {
        // A runtime IN list may shift every subsequent parameter.
        auto slot = filter_slots_;
        if constexpr (std::same_as<Having, detail::unfiltered>)
            for (const auto& node : detail::query_shape(base_).predicate)
                slot += node.operand_count;
        if constexpr (std::same_as<Next, detail::scalar_having>) {
            auto n = next.values.size();
            having_nodes_.push_back({expression_op::relationship, {0, group_.tests.size() - 1}, n ? slot + 1 : 0, n});
            slot += n;
        } else if constexpr (std::same_as<Next, runtime_predicate>) {
            // Mixed scalar/field operands need their original traversal order
            // when binding. Ordinary filters can transfer the node buffer.
            auto nodes = next.related_.values.empty() ? std::move(next.nodes_) : next.nodes_;
            for (auto& node : nodes) {
                if (node.operand_index)
                    node.operand_index += slot;
                if (node.operation == expression_op::relationship)
                    node.column.field_index += group_.tests.size();
            }
            group_.tests.append_range(std::move(next.related_.shapes) | std::views::as_rvalue);
            slot += next.operands_.size() + next.related_.values.size();
            if constexpr (std::same_as<Having, detail::unfiltered>)
                having_nodes_ = std::move(nodes);
            else
                having_nodes_.combine(nodes, {expression_op::logical_and});
        } else {
            Next::template describe<Group>(having_nodes_, slot);
        }

        if constexpr (std::same_as<Having, detail::unfiltered>) {
            return grouped_query<Base, Group, Next>{std::move(base_), std::move(group_), std::move(next),
                std::move(ordering_), std::move(having_nodes_), slot};
        } else {
            auto combined = detail::having_filters{std::move(filter_), std::move(next)};
            if constexpr (!std::same_as<Next, runtime_predicate>)
                having_nodes_.push_back({expression_op::logical_and});
            return grouped_query<Base, Group, decltype(combined)>{std::move(base_), std::move(group_),
                std::move(combined), std::move(ordering_), std::move(having_nodes_), slot};
        }
    }

public:
    using entity_type = typename Base::entity_type;
    using scope_type = Group;
    using detail::typed_projectable<entity_type, Group>::project;

    grouped_query(Base base, Group group, Having filter, std::vector<sort_term> ordering,
                  predicate_tree having_nodes, std::size_t filter_slots = 0)
        : base_(std::move(base)), group_(std::move(group)), filter_(std::move(filter)),
          ordering_(std::move(ordering)), having_nodes_(std::move(having_nodes)),
          filter_slots_(filter_slots) {}

    [[nodiscard]] auto paging() const { return base_.paging(); }

    template<class Visitor>
    void visit(Visitor& bind) const { base_.visit(bind, detail::group_parameters{group_, filter_}); }

    auto bind_group(const auto& item) const
    {
        auto value = detail::bind_scalar<Group>(item);
        if constexpr (Group::expressions) group_.keys.reference(value);
        return value;
    }

    template<detail::scalar_bool Next> requires (Next::template accepts<Group>())
    [[nodiscard]] auto having(this auto self, Next next)
    {
        auto bound = self.bind_group(next);
        self.group_.tests.push_back(std::move(bound.shape));
        return std::move(self).append_filter(detail::scalar_having{std::move(bound.values)});
    }

    template<detail::predicate_for<Group> Next>
    [[nodiscard]] auto having(this auto self, Next next)
    {
        return std::move(self).append_filter(std::move(next));
    }

    [[nodiscard]] auto having(this auto self, runtime_predicate next) requires runtime_keys
    {
        return std::move(self).append_filter(std::move(next));
    }

    template<class... Orders>
        requires (sizeof...(Orders) > 0) && ((detail::order_for<Orders, Group>
            || detail::expression_order<Orders, Group>
            || (runtime_keys && std::same_as<Orders, runtime_order>)) && ...)
    [[nodiscard]] auto order_by(this auto self, Orders... orders)
    {
        auto append = [&]<class O>(const O& order) {
            if constexpr (detail::expression_order<O, Group>) {
                self.group_.orders.append(self.bind_group(order.value));
                self.ordering_.push_back({.column = {}, .direction = order.direction, .related_count = true});
            } else
                self.ordering_.push_back(sort(order));
        };
        (append(orders), ...);
        return self;
    }

    template<class... Items>
        requires runtime_keys && ((detail::aggregate<Items> || detail::window_item<Items>) && ...)
              && (sizeof...(Items) == 0 || detail::valid_selection<Group, Items...>)
    [[nodiscard]] auto project(this auto self, group_keys_t, Items... items)
    {
        using projection = detail::dynamic_group_projection<entity_type, input_scope, Items...>;
        projection output(self.group_.grouping, std::move(items)...);
        return projected_query<decltype(self), projection>{std::move(self), std::move(output)};
    }

    [[nodiscard]] auto distinct(this auto self)
    {
        auto base = std::move(self.base_).distinct();
        return grouped_query<decltype(base), Group, Having>{std::move(base), std::move(self.group_),
            std::move(self.filter_), std::move(self.ordering_), std::move(self.having_nodes_), self.filter_slots_};
    }

    [[nodiscard]] auto limit(this auto self, detail::page_integer auto count)
    {
        auto base = std::move(self.base_).limit(count);
        return grouped_query<decltype(base), Group, Having>{std::move(base), std::move(self.group_),
            std::move(self.filter_), std::move(self.ordering_), std::move(self.having_nodes_), self.filter_slots_};
    }

    [[nodiscard]] auto offset(this auto self, detail::page_integer auto count)
    {
        auto base = std::move(self.base_).offset(count);
        return grouped_query<decltype(base), Group, Having>{std::move(base), std::move(self.group_),
            std::move(self.filter_), std::move(self.ordering_), std::move(self.having_nodes_), self.filter_slots_};
    }

    [[nodiscard]] select_description description() const &
    {
        auto shape = detail::query_shape(base_);
        shape.grouping = group_.grouping;
        shape.having = having_nodes_;
        shape.having_expressions = group_.tests;
        if constexpr (Group::expressions) {
            shape.key_expressions = group_.keys.bindings.shapes;
            shape.duplicate_key = group_.keys.duplicate;
        }
        shape.ordered_counts = group_.orders.shapes;
        shape.ordering = ordering_;
        return shape;
    }

    select_description description() const && = delete;
};

namespace detail {

template<class T, class Role, class Scope>
struct selectable : projectable<T, Role, Scope>, relationship_filters<T>
{
    template<class Edge> requires (Scope::size == 1)
    [[nodiscard]] auto include(this auto self, Edge edge)
    {
        return include_query(std::move(self), std::move(edge));
    }

    using typename projectable<T, Role, Scope>::field_type;
    using projectable<T, Role, Scope>::project;

    // As with group_keys, keep the variable-width prefix in one dynamic_row
    // and retain a fixed, typed result for each following expression.
    template<std::ranges::input_range Range, class... Items>
        requires ((window_item<Items> || count_item<Items> || computed<Items>) && ...) && std::same_as<std::ranges::range_value_t<Range>, field_type>
              && valid_selection<Scope, Items...>
    [[nodiscard]] auto project(this auto self, Range&& fields, Items... items)
        -> result<projected_query<decltype(self), dynamic_group_projection<T, Scope, Items...>>>
    {
        using projection = dynamic_group_projection<T, Scope, Items...>;
        auto prefix = dynamic_projection<T, selection_scope_t<T, Scope>>::make(std::forward<Range>(fields));
        if (!prefix)
            return refql::unexpected(std::move(prefix.error()));
        return projected_query<decltype(self), projection>{
            std::move(self), projection(std::move(*prefix), std::move(items)...)};
    }

private:
    template<class Query, class Group>
    static auto take_ordering(Query& self, Group& group)
    {
        std::vector<sort_term> sorts;
        if constexpr (requires { self.ordering; }) {
            if constexpr (!self.ordering.empty())
                sorts.assign(self.ordering.begin(), self.ordering.end());
        } else {
            sorts = std::move(self.ordering_);
            if constexpr (Group::expressions) {
                auto first = self.counts_.values.begin();
                for (auto& shape : self.counts_.shapes) {
                    auto end = std::ranges::next(first, shape.parameters(), self.counts_.values.end());
                    bound_relationship order{std::move(shape), {std::make_move_iterator(first), std::make_move_iterator(end)}};
                    group.keys.reference(order);
                    group.orders.append(std::move(order));
                    first = end;
                }
                self.counts_ = {};
            } else {
                group.orders = std::exchange(self.counts_, {});
            }
        }
        return sorts;
    }

public:
    template<class... Keys> requires ((typed_field<Keys> || row_value<Keys>) && ...) && valid_selection<Scope, Keys...>
    [[nodiscard]] auto group_by(this auto self, Keys... keys)
        requires (grouped_ordering<decltype(self), group_scope<Scope, Keys...>>())
    {
        group_scope<Scope, Keys...> group;
        if constexpr (decltype(group)::expressions) {
            auto add = [&]<class K>(const K& key) {
                if constexpr (computed<K>) group.keys.add(bind_scalar<Scope>(key));
            };
            (add(keys), ...);
        }
        auto sorts = take_ordering(self, group);
        return grouped_query<decltype(self), decltype(group)>{
            std::move(self), std::move(group), {}, std::move(sorts), {}};
    }

    template<std::ranges::input_range R>
        requires std::same_as<std::ranges::range_value_t<R>, field_type>
    [[nodiscard]] auto group_by(this auto self, R&& keys)
        -> result<grouped_query<decltype(self), group_scope<Scope>>>
    {
        group_scope<Scope> group;
        std::array<bool, Scope::columns.size()> seen{};
        if constexpr (std::ranges::sized_range<R>)
            group.grouping.reserve(std::min<std::size_t>(std::ranges::size(keys), seen.size()));
        for (field_type key : keys) {
            if (seen[key.index()])
                return refql::unexpected(error{-1, -1,
                    "duplicate grouping key: " + std::string(key.name()), "group_by"});
            seen[key.index()] = true;
            group.grouping.push_back(key.column());
        }
        if (group.grouping.empty())
            return refql::unexpected(error{-1, -1, "empty grouping", "group_by"});
        auto sorts = take_ordering(self, group);
        return grouped_query<decltype(self), group_scope<Scope>>{
            std::move(self), std::move(group), {}, std::move(sorts), {}};
    }

    template<class... More> requires (std::same_as<More, field_type> && ...)
    [[nodiscard]] auto group_by(this auto self, field_type first, More... rest)
    {
        return std::move(self).group_by(std::array{first, rest...});
    }

    [[nodiscard]] auto group_by(this auto self, std::initializer_list<field_type> keys)
    {
        return std::move(self).group_by(std::span{keys});
    }
};

} // namespace detail
} // namespace refql

#endif // REFQL_GROUP_H
