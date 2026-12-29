#ifndef REFQL_EXECUTION_H
#define REFQL_EXECUTION_H

#include <limits>

#include <refql/operations.hpp>
#include <refql/query/dynamic_batch.hpp>
#include <refql/query/dynamic_select.hpp>
#include <refql/query/borrowed.hpp>

namespace refql { struct memory_resource; }

namespace refql::detail {

enum class retrieval { eager, batch, lazy, borrowed, pmr_eager, pmr_batch, pmr_lazy };

// Probe the opening operation without imposing a common backend writer type.
struct open_request_probe
{
    template<class Writer>
    operator open_select_request<Writer>() const;
};

template<class DB, class... Options>
concept cursor_backend = sizeof...(Options) <= 1 && requires(DB& db, open_request_probe request,
                                                             const Options&... options) {
    open_select(db, request, options...);
};

template<class Scope, class Projection>
result<void> validate_select(const Projection& projection, const select_description& description,
                             std::int64_t limit, std::int64_t offset)
{
    if constexpr (requires { projection.valid_arguments(); })
        if (!projection.valid_arguments())
            return refql::unexpected(error{-1, -1, "invalid window offset or frame", "select"});
    if (limit < 0 || offset < 0)
        return refql::unexpected(error{-1, -1, "limit or offset outside [0, INT64_MAX]", "select"});

    // An empty span means all columns to the backend. A moved-from runtime
    // selection must never silently turn into a full-entity query.
    if constexpr (!std::same_as<Projection, record_projection<typename Projection::entity_type>>) {
        if (projection.fields().empty())
            return refql::unexpected(error{-1, -1, "empty projection", "select"});
        if (description.grouping.empty() && !description.ordering.empty()
            && projection.fields().front().window == window_kind::none
            && projection.fields().front().aggregate != aggregate_kind::none)
            return refql::unexpected(error{-1, -1, "ungrouped aggregate cannot order by a source field", "select"});
    }
    if constexpr (grouped_scope<Scope>) {
        if (description.duplicate_key)
            return refql::unexpected(error{-1, -1, "duplicate computed grouping key", "select"});
        if (description.grouping.empty())
            return refql::unexpected(error{-1, -1, "empty grouping", "select"});
        auto allowed = [&](projection_term term) {
            return term.aggregate != aggregate_kind::none
                || std::ranges::contains(description.grouping, term.column);
        };
        for (auto order : description.ordering)
            if (!order.related_count && !allowed(order.expression()))
                return refql::unexpected(error{-1, -1, "ordering field is not a grouping key", "select"});

        if constexpr (!static_grouped_scope<Scope>) {
            for (auto field : projection.fields())
                if (field.arithmetic.operation != arithmetic_op::expression && field.window == window_kind::none && (!allowed(field) || (field.arithmetic.operation != arithmetic_op::none
                    && !field.arithmetic.parameter && !allowed({field.arithmetic.right}))))
                    return refql::unexpected(error{-1, -1, "projection field is not a grouping key", "select"});
            for (auto node : description.having) {
                using enum expression_op;
                if (node.operation != logical_and && node.operation != logical_or
                    && node.operation != logical_not && node.operation != relationship
                    && (!allowed(node.expression()) || (node.compares_fields() && !allowed({node.other}))))
                    return refql::unexpected(error{-1, -1, "HAVING field is not a grouping key", "select"});
            }
        }
    }
    return {};
}

// Borrow eager projections. A cursor materializes its own decoder.
template<class Projection>
decltype(auto) decoder_for(Projection&& projection)
{
    if constexpr (requires { projection.make_decoder(); })
        return projection.make_decoder();
    else
        return std::forward<Projection>(projection);
}

template<class Rows>
result<Rows> collect_decoded(auto& db, select_description description, auto& write, auto& decoder, Rows rows)
{
    auto read = [&](const auto& row) -> result<void> {
        auto value = decoder.decode(row);
        if (!value)
            return refql::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_select(db, {description, write, read, rows});
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return rows;
}

template<class DB, class Projection, class Write>
result<std::vector<typename Projection::row_type>> collect_rows(
    DB& db, const Projection& projection, select_description description, Write& write)
{
    std::vector<typename Projection::row_type> rows;
    auto&& decoder = decoder_for(projection);
    return collect_decoded(db, description, write, decoder, std::move(rows));
}

template<class DB, class Projection, class Write>
auto open_rows(DB& db, Projection&& projection,
               select_description description, Write& write, const auto&... options)
{
    auto cursor = open_select(db, {description, write}, options...);
    using decoder = std::remove_cvref_t<decltype(decoder_for(projection))>;
    using row_type = typename std::remove_cvref_t<Projection>::row_type;
    using rows = result_set<row_type, typename decltype(cursor)::value_type, decoder>;
    if (!cursor)
        return result<rows>{refql::unexpected(std::move(cursor.error()))};
    return result<rows>{std::in_place, std::move(*cursor), decoder_for(std::forward<Projection>(projection))};
}

// SET, WHERE and SELECT values share the same one-based binding contract.
auto query_writer(const auto& query, const char* operation, const auto&... projections)
{
    return [&query, operation, &projections...](auto& writer) -> result<void> {
        result<void> status;
        int slot = 0;
        auto bind = [&](const auto& value) {
            if (!status)
                return;
            if (slot == std::numeric_limits<int>::max()) {
                status = refql::unexpected(error{-1, -1, "too many parameters", operation});
                return;
            }
            status = bind_value(writer, ++slot, value);
        };
        auto project = [&](const auto& projection) {
            if constexpr (requires { projection.visit(bind); })
                projection.visit(bind);
        };
        if constexpr (sizeof...(projections) && !requires { query.combination; })
            (project(projections), ...);
        query.visit(bind);
        return status;
    };
}

// The same visitor and collectors run on a connection or a prepared handle.
template<retrieval Mode, class DB, class Query, class Projection>
auto dispatch_select(DB& db, const Query& query, Projection&& projection, select_description description,
                     auto&... args)
{
    auto write = query_writer(query, "select", projection);

    if constexpr (Mode == retrieval::pmr_eager || Mode == retrieval::pmr_lazy || Mode == retrieval::pmr_batch)
        return dispatch_pmr<Mode>(db, projection, description, write, args...);
    else if constexpr (Mode == retrieval::borrowed)
        return visit_rows<std::remove_cvref_t<Projection>>(db, description, write, args...);
    else if constexpr (Mode == retrieval::lazy)
        return open_rows(db, std::forward<Projection>(projection), description, write, args...);
    else if constexpr (Mode == retrieval::batch)
        return collect_batch(db, projection, description, write);
    else
        return collect_rows(db, projection, description, write);
}

// Source arrays and spans are borrowed only during synchronous dispatch.
template<class Query, class Projection, class Sources, class Run>
auto with_description(const Query& query, const Projection& projection, const Sources& sources, Run run)
{
    auto description = query_shape(query);
    auto [limit, offset] = query.paging();
    return validate_select<typename Query::scope_type>(projection, description, limit, offset).and_then([&] {
        description.sources = sources;
        description.projection = projection.fields();
        auto dispatch = [&] {
            if constexpr (requires(typename Projection::window_storage& storage) {
                              projection.template describe_windows<typename Query::scope_type>(storage);
                          }) {
                typename Projection::window_storage storage;
                auto specs = projection.template describe_windows<typename Query::scope_type>(storage);
                description.windows = specs;
                return run(description);
            } else {
                return run(description);
            }
        };
        auto with_counts = [&] {
            if constexpr (requires { projection.describe_counts(); }) {
                auto counts = projection.describe_counts();
                description.projected_counts = counts;
                return dispatch();
            } else {
                return dispatch();
            }
        };
        if constexpr (requires(typename Projection::expression_storage& storage) {
                          projection.template describe_values<typename Query::scope_type>(storage);
                      }) {
            typename Projection::expression_storage storage;
            auto programs = projection.template describe_values<typename Query::scope_type>(storage);
            description.expressions = programs;
            return with_counts();
        } else {
            return with_counts();
        }
    });
}

template<retrieval Mode, class Projection, class DB, class Query>
auto execute_query(DB& db, const Query& query, Projection&& projection, auto&... args)
{
    return with_description(query, projection, Query::scope_type::describe_sources(db), [&](auto description) {
        return dispatch_select<Mode>(db, query, std::forward<Projection>(projection), description, args...);
    });
}

// A joined row needs an explicit projection. Only a single source can
// supply the implicit full entity.
template<class Query>
concept entity_query = (Query::scope_type::size == 1) && std::derived_from<Query,
    projectable<typename Query::entity_type, typename Query::role_type>>;

} // namespace refql::detail

#endif // REFQL_EXECUTION_H
