#ifndef REFQL_RELATIONSHIP_PREDICATE_H
#define REFQL_RELATIONSHIP_PREDICATE_H

#include <refql/query/relationship_path.hpp>

namespace refql::detail {

template<class Edge>
bound_relationship describe_test(const Edge& edge, relationship_test test)
{
    using Q = typename Edge::query_type;
    static_assert(!requires { edge.query.projection; } && !requires { edge.query.edges; },
                  "a relationship test accepts filters, not projections or includes");
    if constexpr (requires { Q::description.has_limit; }) {
        static_assert(!Q::description.has_limit && !Q::description.has_offset
            && Q::description.ordering.empty() && !Q::description.distinct,
            "a relationship test cannot order, page or deduplicate its input");
    }
    bound_relationship result;
    auto& condition = result.shape;
    condition.test = test;
    auto d = query_shape(edge.query);
    if (d.has_limit || d.has_offset || !d.ordering.empty() || d.distinct || !d.grouping.empty()
        || !d.having.empty() || d.combination) {
        condition.issue = relationship_issue::modifiers;
        return result;
    }
    condition.sources = Q::scope_type::sources;
    condition.joins.assign_range(d.joins);
    condition.predicate.assign_range(d.predicate);
    condition.nested.assign_range(d.relationships);
    for (auto part : edge.parts) {
        condition.correlation.push_back({Edge::single ? part.local : part.target,
            {Edge::junction ? 1u : 0u, Edge::single ? part.target : part.local}});
    }
    auto capture = [&](const auto& value) { result.add(value); };
    edge.query.visit(capture);
    return result;
}

template<class Parent, class Path>
auto relationship_filter(Path path, relationship_test test)
{
    auto edge = directed<Parent>(std::move(path));
    return dynamic_predicate<Parent>::related(describe_test(edge, test));
}

template<class Parent>
struct count_expression : related_count_tag, scalar_tag
{
    using value_type = std::int64_t;
    using parent_type = Parent;
    bound_relationship relation;
    static constexpr bool runtime_shape = true;
    static constexpr bool compact = false;

    template<class S>
    static consteval bool accepts() { return !grouped_scope<S> && S::template accepts<Parent, unqualified>(); }

    template<class S>
    static consteval bool nullable() { return false; }

    template<class S>
    static consteval calculation describe()
    {
        return {.operation = arithmetic_op::expression, .domain = aggregate_input::i64};
    }

    template<class S>
    void emit(value_storage& storage) const
    {
        storage.conditions.push_back(relation.shape);
        storage.conditions.back().outer_source = S::template source_index<Parent, unqualified>();
        storage.nodes.push_back({value_operation::related_count, aggregate_input::i64});
    }

    void visit(auto& bind) const { relation.visit(bind); }

    auto ascending(this auto self) { return count_order<Parent>{std::move(self.relation), sort_direction::ascending}; }
    auto descending(this auto self) { return count_order<Parent>{std::move(self.relation), sort_direction::descending}; }

    auto compare(this auto self, expression_op op, integer_value auto n)
    {
        self.relation.shape.comparison = op;
        if (!std::in_range<std::int64_t>(n))
            self.relation.shape.issue = relationship_issue::count_overflow;
        self.relation.add(static_cast<std::int64_t>(n));
        return dynamic_predicate<Parent>::related(std::move(self.relation));
    }

    auto operator==(this auto self, integer_value auto n) { return std::move(self).compare(expression_op::equal, n); }
    auto operator!=(this auto self, integer_value auto n) { return std::move(self).compare(expression_op::not_equal, n); }
    auto operator<(this auto self, integer_value auto n) { return std::move(self).compare(expression_op::less, n); }
    auto operator<=(this auto self, integer_value auto n) { return std::move(self).compare(expression_op::less_equal, n); }
    auto operator>(this auto self, integer_value auto n) { return std::move(self).compare(expression_op::greater, n); }
    auto operator>=(this auto self, integer_value auto n) { return std::move(self).compare(expression_op::greater_equal, n); }
};

} // namespace refql::detail

namespace refql {

template<class Edge>
[[nodiscard]] auto has(Edge edge)
{
    return detail::relationship_filter<typename Edge::parent>(std::move(edge), relationship_test::exists);
}

template<class Edge>
[[nodiscard]] auto missing(Edge edge)
{
    return detail::relationship_filter<typename Edge::parent>(std::move(edge), relationship_test::missing);
}

template<class Edge>
[[nodiscard]] auto related_count(const Edge& edge)
{
    return detail::count_expression<typename Edge::parent>{{}, {}, detail::describe_test(edge, relationship_test::count)};
}

} // namespace refql

#endif // REFQL_RELATIONSHIP_PREDICATE_H
