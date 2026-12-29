#ifndef REFQL_COMBINATION_H
#define REFQL_COMBINATION_H

#include <refql/query/prepared_select.hpp>

namespace refql {

namespace detail {

template<class Q>
concept read_query = requires { typename Q::row_type; typename Q::scope_type; }
    && (entity_query<Q> || requires(const Q& q) { q.base; q.projection; } || requires { Q::combination; });

template<class Q>
concept compound_read = read_query<Q> && requires { Q::combination; };

template<read_query Q>
decltype(auto) output_of(const Q& q)
{
    if constexpr (requires { Q::combination; })
        return output_of(q.left);
    else if constexpr (requires { q.projection; })
        return (q.projection);
    else
        return record_projection<typename Q::entity_type>{};
}

template<class Q>
using output_of_t = std::remove_cvref_t<decltype(output_of(std::declval<const Q&>()))>;

template<read_query Q>
void visit_read(const Q& query, auto& bind)
{
    if constexpr (requires { query.projection; }) {
        if constexpr (requires { query.projection.visit(bind); })
            query.projection.visit(bind);
        query.base.visit(bind);
    } else {
        query.visit(bind);
    }
}

template<read_query Q>
struct read_bindings
{
    const Q& query;
    void visit(auto& bind) const { visit_read(query, bind); }
};

template<combination_kind Kind, read_query L, read_query R>
struct combined_query
{
    static constexpr auto combination = Kind;
    using scope_type = typename L::scope_type;
    using row_type = typename L::row_type;
    L left;
    R right;
    column_ref outer{std::dynamic_extent, 0};
    column_ref inner{};
    relationship_bindings operands{};
    void visit(auto& bind) const
    {
        visit_read(left, bind);
        visit_read(right, bind);
        for (const auto& value : operands.values) bind(value);
    }
};

template<class L, class R>
consteval bool same_layout()
{
    using A = output_of_t<L>;
    using B = output_of_t<R>;
    if constexpr (!std::same_as<typename L::row_type, typename R::row_type>)
        return false;
    else if constexpr (requires { A::output_names; B::output_names; })
        return std::ranges::equal(A::output_names, B::output_names);
    else if constexpr (requires { A::output_names; })
        return std::ranges::equal(A::output_names, entity_descriptor<typename L::row_type>::names);
    else if constexpr (requires { B::output_names; })
        return std::ranges::equal(B::output_names, entity_descriptor<typename R::row_type>::names);
    else
        return true;
}

template<class DB, read_query Q, class Run>
auto describe_read(DB& db, const Q& q, Run run)
{
    if constexpr (requires { Q::combination; }) {
        return describe_read(db, q.left, [&](select_description left) {
            return describe_read(db, q.right, [&](select_description right) -> decltype(run(left)) {
                if constexpr (Q::combination <= combination_kind::except
                              && !requires { output_of_t<Q>::fields(); }
                              && !requires { typename output_of_t<Q>::values; }) {
                    if (!std::ranges::equal(left.projection, right.projection))
                        return refql::unexpected(error{-1, -1, "runtime projection layouts differ", "set"});
                }
                query_combination tree{Q::combination, left, right};
                if constexpr (Q::combination == combination_kind::with) {
                    tree.cte = Q::identity;
                    tree.names = Q::names;
                    tree.recursive = Q::recursive;
                } else {
                    tree.outer = q.outer;
                    tree.inner = q.inner;
                    tree.operands = q.operands.shapes;
                }
                left.combination = &tree;
                return run(left);
            });
        });
    } else {
        const auto sources = Q::scope_type::describe_sources(db);
        if constexpr (requires { q.base; })
            return with_description(q.base, q.projection, sources, run);
        else
            return with_description(q, output_of(q), sources, run);
    }
}

template<class L, class R>
concept set_operands = read_query<L> && read_query<R> && (same_layout<L, R>());

template<class F, class Q>
concept source_field = (typed_field<F> && in_scope<F, typename Q::scope_type>)
    || (row_value<F> && value_allowed<row_scope_t<typename Q::scope_type>, F>());

template<class Query, class F>
column_ref link_operand(relationship_bindings& operands, const F& field)
{
    using scope = row_scope_t<typename Query::scope_type>;
    if constexpr (typed_field<F>) return projected_column<scope, F>();
    else {
        auto index = operands.shapes.size();
        operands.append(bind_scalar<scope>(field));
        return {std::dynamic_extent, index};
    }
}

template<combination_kind Kind, class L, class R, class A, class B>
auto correlated(L left, R right, const A& outer, const B& inner)
{
    combined_query<Kind, L, R> query{std::move(left), std::move(right)};
    query.outer = link_operand<L>(query.operands, outer);
    query.inner = link_operand<R>(query.operands, inner);
    return query;
}

template<class L, class R, class A, class B>
concept correlation = source_field<A, L> && source_field<B, R>
    && std::same_as<typename A::value_type, typename B::value_type>;

template<class Q>
using root_entity = typename Q::scope_type::template source_at<0>::entity_type;

template<class Q>
using read_field = dynamic_field<root_entity<Q>, selection_scope_t<root_entity<Q>, typename Q::scope_type>>;

template<combination_kind Kind, class L, class R>
auto runtime_correlation(L left, R right, read_field<L> outer, read_field<R> inner)
{
    using query = combined_query<Kind, L, R>;
    return outer.template visit<query>([&](auto a) {
        return inner.template visit<query>([&](auto b) requires correlation<L, R, decltype(a), decltype(b)> {
            return query{std::move(left), std::move(right), outer.column(), inner.column()};
        });
    });
}

template<class Cursor>
auto read_single(result<Cursor> cursor, bool unique) -> result<std::optional<typename Cursor::row_type>>
{
    if (!cursor)
        return refql::unexpected(std::move(cursor.error()));
    auto row = cursor->next();
    if (!row)
        return row;
    if (unique && *row) {
        auto extra = cursor->next();
        if (!extra)
            return refql::unexpected(std::move(extra.error()));
        if (*extra)
            return refql::unexpected(error{-1, -1, "more than one matching row", "one"});
    }
    if (auto closed = cursor->close(); !closed)
        return refql::unexpected(std::move(closed.error()));
    return row;
}

} // namespace detail

template<class L, class R> requires detail::set_operands<L, R>
[[nodiscard]] auto union_all(L left, R right)
{
    return detail::combined_query<combination_kind::union_all, L, R>{std::move(left), std::move(right)};
}

template<class L, class R> requires detail::set_operands<L, R>
[[nodiscard]] auto union_distinct(L left, R right)
{
    return detail::combined_query<combination_kind::union_distinct, L, R>{std::move(left), std::move(right)};
}

template<class L, class R> requires detail::set_operands<L, R>
[[nodiscard]] auto intersect(L left, R right)
{
    return detail::combined_query<combination_kind::intersect, L, R>{std::move(left), std::move(right)};
}

template<class L, class R> requires detail::set_operands<L, R>
[[nodiscard]] auto except(L left, R right)
{
    return detail::combined_query<combination_kind::except, L, R>{std::move(left), std::move(right)};
}

template<detail::read_query L, detail::read_query R>
[[nodiscard]] auto where_exists(L left, R right)
{
    return detail::combined_query<combination_kind::exists, L, R>{std::move(left), std::move(right)};
}

template<detail::read_query L, detail::read_query R, class A, class B>
    requires detail::correlation<L, R, A, B>
[[nodiscard]] auto where_exists(L left, R right, A outer, B inner)
{
    return detail::correlated<combination_kind::exists>(std::move(left), std::move(right), outer, inner);
}

template<detail::read_query L, detail::read_query R>
[[nodiscard]] auto where_not_exists(L left, R right)
{
    return detail::combined_query<combination_kind::not_exists, L, R>{std::move(left), std::move(right)};
}

template<detail::read_query L, detail::read_query R, class A, class B>
    requires detail::correlation<L, R, A, B>
[[nodiscard]] auto where_not_exists(L left, R right, A outer, B inner)
{
    return detail::correlated<combination_kind::not_exists>(std::move(left), std::move(right), outer, inner);
}

template<detail::read_query L, detail::read_query R, class F>
    requires detail::source_field<F, L>
          && std::same_as<typename F::value_type, typename detail::unwrap_optional<typename R::row_type>::type>
[[nodiscard]] auto where_in(L left, F field, R right)
{
    detail::combined_query<combination_kind::in, L, R> query{std::move(left), std::move(right)};
    query.outer = detail::link_operand<L>(query.operands, field);
    return query;
}

template<detail::read_query L, detail::read_query R>
[[nodiscard]] auto where_exists(L left, R right, detail::read_field<L> a, detail::read_field<R> b)
{
    return detail::runtime_correlation<combination_kind::exists>(std::move(left), std::move(right), a, b);
}

template<detail::read_query L, detail::read_query R>
[[nodiscard]] auto where_not_exists(L left, R right, detail::read_field<L> a, detail::read_field<R> b)
{
    return detail::runtime_correlation<combination_kind::not_exists>(std::move(left), std::move(right), a, b);
}

template<detail::read_query L, detail::read_query R>
[[nodiscard]] auto where_in(L left, detail::read_field<L> field, R right)
{
    using query = detail::combined_query<combination_kind::in, L, R>;
    return field.template visit<query>([&](auto f) -> result<query> {
        if constexpr (detail::batch_projection<detail::output_of_t<R>>) {
            auto terms = detail::output_of(right).fields();
            if (terms.size() == 1) {
                template for (constexpr auto column : R::scope_type::columns) {
                    using F = typename detail::scoped_field<typename R::scope_type, column>::type;
                    if constexpr (std::same_as<typename F::value_type, typename decltype(f)::value_type>) {
                        if (terms.front().column == column)
                            return query{std::move(left), std::move(right), field.column()};
                    }
                }
            }
        } else if constexpr (requires { where_in(left, f, right); }) {
            return where_in(std::move(left), f, std::move(right));
        }
        return refql::unexpected(error{-1, -1, "expected one compatible subquery column", "where_in"});
    });
}

template<detail::preparable_backend DB, detail::compound_read Q>
[[nodiscard]] auto prepare_select(DB& db, const Q& query)
{
    return detail::describe_read(db, query, [&](select_description d) {
        return prepare_select_handle(db, d).transform([&](auto&& handle) {
            using plan = detail::prepared_select<Q, Q, detail::output_of_t<Q>,
                                                 std::remove_cvref_t<decltype(handle)>>;
            return plan(std::move(handle), {}, d);
        });
    });
}

template<class DB, detail::compound_read Q>
[[nodiscard]] auto execute(DB& db, const Q& query)
{
    return detail::describe_read(db, query, [&](select_description d) {
        auto write = detail::query_writer(query, "select");
        return detail::collect_rows(db, detail::output_of(query), d, write);
    });
}

template<class DB, detail::compound_read Q, class... Options>
[[nodiscard]] auto stream(DB& db, const Q& query, const Options&... options)
{
    return detail::describe_read(db, query, [&](select_description d) {
        auto write = detail::query_writer(query, "select");
        return detail::open_rows(db, detail::output_of(query), d, write, options...);
    });
}

template<class DB, detail::compound_read Q>
    requires detail::batch_projection<detail::output_of_t<Q>>
[[nodiscard]] auto execute_batch(DB& db, const Q& query)
{
    return detail::describe_read(db, query, [&](select_description d) {
        auto write = detail::query_writer(query, "select");
        return detail::collect_batch(db, detail::output_of(query), d, write);
    });
}

template<class DB, detail::compound_read Q, class Visitor, class... Options>
    requires detail::cursor_backend<DB, Options...> && detail::view_visitor<Visitor, detail::output_of_t<Q>>
[[nodiscard]] result<void> for_each_view(DB& db, const Q& query,
                                         Visitor&& visit, const Options&... options)
{
    return detail::describe_read(db, query, [&](select_description d) {
        auto write = detail::query_writer(query, "select");
        return detail::visit_rows<detail::output_of_t<Q>>(db, d, write, visit, options...);
    });
}

template<class DB, detail::read_query Q>
[[nodiscard]] result<bool> exists(DB& db, const Q& query)
{
    return detail::describe_read(db, query, [&](select_description d) -> result<bool> {
        query_combination tree{combination_kind::probe, d};
        d.combination = &tree;
        detail::read_bindings<Q> input{query};
        auto bind = detail::query_writer(input, "exists");
        bool found = false;
        auto read = [&](const auto& row) -> result<void> {
            return read_value<bool>(row, 0).transform([&](bool value) { found = value; });
        };
        auto status = execute_select(db, {d, bind, read});
        if (!status)
            return refql::unexpected(std::move(status.error()));
        return found;
    });
}

template<class DB, detail::read_query Q>
[[nodiscard]] auto first(DB& db, const Q& query) { return detail::read_single(stream(db, query), false); }

template<class DB, detail::read_query Q>
[[nodiscard]] auto one(DB& db, const Q& query) { return detail::read_single(stream(db, query), true); }

} // namespace refql

#endif // REFQL_COMBINATION_H
