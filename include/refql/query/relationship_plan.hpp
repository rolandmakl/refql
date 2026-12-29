#ifndef REFQL_RELATIONSHIP_PLAN_H
#define REFQL_RELATIONSHIP_PLAN_H

#include <refql/query/relationship_result.hpp>

namespace refql::detail {

template<class Q>
decltype(auto) relation_base(const Q& q)
{
    if constexpr (hierarchy_query<Q>) return relation_base(q.base);
    else if constexpr (requires { q.base; }) return (q.base);
    else return (q);
}

template<class Q>
decltype(auto) relation_projection(const Q& q)
{
    if constexpr (hierarchy_query<Q>) return relation_projection(q.base);
    else if constexpr (requires { q.projection; }) return (q.projection);
    else return record_projection<typename Q::entity_type>{};
}

template<class Q>
void visit_relation(const Q& q, auto bind)
{
    if constexpr (requires { relation_projection(q).visit(bind); })
        relation_projection(q).visit(bind);
    relation_base(q).visit(bind);
}

template<class Q>
std::size_t relation_parameters(const Q& q)
{
    std::size_t count = 0;
    visit_relation(q, [&](const auto&) { ++count; });
    return count;
}

// Never retain the description's spans. The plan owns the executable handles
// and snapshots of the runtime shape, without borrowing the database or query.
template<class Handle>
struct relation_step
{
    runtime_clauses clauses;
    runtime_selection projection;
    std::vector<link_part> link;
    std::size_t capacity;
    Handle statement;
    std::optional<Handle> page;
};

template<class Handle>
using relation_steps = std::vector<relation_step<Handle>>;

template<class Q>
concept projected_parent = hierarchy_query<Q> && requires(const Q& q) { q.base.projection; };

// Association columns are private to the loader. Never change public
// positions, even if a runtime projection includes a key itself.
template<projected_parent Q>
auto association_fields(const Q& q)
{
    std::vector<std::size_t> fields;
    auto add = [&]<class Edge>(const Edge& edge) {
        for (auto part : edge.parts) {
            auto i = Edge::single ? part.local : part.target;
            if (!std::ranges::contains(fields, i)) fields.push_back(i);
        }
    };
    std::apply([&](const auto&... edges) { (add(edges), ...); }, q.edges);
    return fields;
}

template<class DB, class Q, class Run>
result<void> describe_relation(DB& db, const Q& q, Run run)
{
    const auto& base = relation_base(q);
    using scope = typename std::remove_cvref_t<decltype(base)>::scope_type;
    auto sources = scope::describe_sources(db);
    return with_description(base, relation_projection(q), sources, [&](select_description d) -> result<void> {
        if (d.distinct || !d.grouping.empty() || !d.windows.empty()
            || std::ranges::any_of(d.projection, [](auto term) { return term.aggregate != aggregate_kind::none; }))
            return relation_error("expected a row-preserving relationship query");
        std::vector<projection_term> fields;
        if (d.sources.size() > 1 && d.projection.empty()) {
            for (std::size_t i = 0; i < d.sources.front().table.columns.size(); ++i)
                fields.push_back({{0, i}});
            d.projection = fields;
        }
        if constexpr (projected_parent<Q>) {
            fields.assign(d.projection.begin(), d.projection.end());
            for (auto i : association_fields(q))
                fields.push_back({{0, i}});
            d.projection = fields;
        }
        return run(d);
    });
}

template<class Q, class F>
result<void> visit_edges(const Q& q, F& visit)
{
    if constexpr (hierarchy_query<Q>) {
        template for (constexpr auto i : std::views::iota(std::size_t{}, std::tuple_size_v<decltype(q.edges)>)) {
            const auto& edge = std::get<i>(q.edges);
            if (auto ok = visit(edge); !ok) return ok;
            if (auto ok = visit_edges(edge.query, visit); !ok) return ok;
        }
    }
    return {};
}

template<class H, class Q>
result<void> check_hierarchy(const relation_steps<H>& steps, const Q& query)
{
    shape_only db;
    std::size_t i = 0;
    auto check = [&](const auto& q, std::span<const link_part> link) {
        const auto& step = steps[i++];
        return describe_relation(db, q, [&](select_description d) -> result<void> {
            if (!step.clauses.matches(d) || !step.projection.matches(d) || !std::ranges::equal(step.link, link))
                return relation_error("query shape differs from prepared relationship");
            return {};
        });
    };
    if (auto ok = check(query, {}); !ok) return ok;
    auto child = [&](const auto& edge) { return check(edge.query, edge.parts); };
    return visit_edges(query, child);
}

enum class relation_use { immediate, prepared, streaming };

template<class H, class Q>
result<void> prepare_hierarchy(auto& db, const Q& query, relation_steps<H>& steps, relation_use use)
{
    auto root = describe_relation(db, query, [&](select_description d) -> result<void> {
        auto stmt = prepare_select_handle(db, d);
        if (!stmt) return refql::unexpected(std::move(stmt.error()));
        steps.push_back({runtime_clauses(d), runtime_selection(d), {}, 0, std::move(*stmt), {}});
        if (use != relation_use::immediate && !d.sources.front().table.key().empty()) {
            // Complete the order to make page boundaries deterministic even for ties.
            std::vector<sort_term> order(d.ordering.begin(), d.ordering.end());
            for (auto key : d.sources.front().table.key())
                if (std::ranges::none_of(order, [key](auto term) { return !term.related_count && term.column.field_index == key; }))
                    order.push_back({{0, key}, sort_direction::ascending});
            d.ordering = order;
            d.has_limit = d.has_offset = true;
            auto page = prepare_select_handle(db, d);
            if (!page) return refql::unexpected(std::move(page.error()));
            steps.front().page.emplace(std::move(*page));
        }
        return {};
    });
    if (!root) return root;

    auto child = [&]<class Edge>(const Edge& edge) {
        return describe_relation(db, edge.query, [&](select_description d) -> result<void> {
            if (Edge::single && (d.has_limit || d.has_offset))
                return relation_error("paging would hide to_one cardinality errors");
            const auto maximum = relationship_capacity(db);
            const auto fixed = relation_parameters(edge.query) + 1;
            if (edge.parts.empty() || maximum < fixed || maximum - fixed < edge.parts.size())
                return relation_error("no relationship key fits the parameter limit");
            const auto capacity = std::min<std::size_t>(128, (maximum - fixed) / edge.parts.size());
            std::vector<column_ref> columns;
            for (auto part : edge.parts)
                columns.push_back({Edge::junction ? 1u : 0u, Edge::single ? part.target : part.local});
            auto table = describe_table(db, std::type_identity<typename Edge::match_type>{});
            auto stmt = prepare_relationship(db, table, {d, columns, capacity});
            if (!stmt) return refql::unexpected(std::move(stmt.error()));
            steps.push_back({runtime_clauses(d), runtime_selection(d), {edge.parts.begin(), edge.parts.end()},
                             capacity, std::move(*stmt), {}});
            return {};
        });
    };
    return visit_edges(query, child);
}

} // namespace refql::detail

#endif // REFQL_RELATIONSHIP_PLAN_H
