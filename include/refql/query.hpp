#pragma once

#include <limits>

#include <refql/operations.hpp>
#include <refql/query/dynamic_batch.hpp>
#include <refql/query/dynamic_select.hpp>
#include <refql/result_set.hpp>

namespace refql {

namespace detail {

enum class retrieval { eager, batch, lazy };

// Probe the opening operation without imposing a common backend writer type.
struct open_request_probe
{
    template<class Writer>
    operator open_select_request<Writer>() const;
};

template<class DB>
concept cursor_backend = requires(DB& db, open_request_probe request) {
    open_select(db, request);
};

template<class Scope, class Projection>
result<void> validate_select(const Projection& projection, const select_description& description,
                             std::int64_t limit, std::int64_t offset)
{
    if (limit < 0 || offset < 0)
        return std::unexpected(error{-1, -1, "limit or offset outside [0, INT64_MAX]", "select"});

    // An empty span means all columns to the backend. A moved-from runtime
    // selection must never silently turn into a full-entity query.
    if constexpr (!std::same_as<Projection, record_projection<typename Projection::entity_type>>) {
        if (projection.fields().empty())
            return std::unexpected(error{-1, -1, "empty projection", "select"});
        if (description.grouping.empty() && !description.ordering.empty()
            && projection.fields().front().aggregate != aggregate_kind::none)
            return std::unexpected(error{-1, -1, "ungrouped aggregate cannot order by a source field", "select"});
    }
    if constexpr (grouped_scope<Scope>) {
        if (description.grouping.empty())
            return std::unexpected(error{-1, -1, "empty grouping", "select"});
        auto allowed = [&](projection_term term) {
            return term.aggregate != aggregate_kind::none
                || std::ranges::contains(description.grouping, term.column);
        };
        for (auto order : description.ordering)
            if (!allowed(order.expression()))
                return std::unexpected(error{-1, -1, "ordering field is not a grouping key", "select"});

        if constexpr (!static_grouped_scope<Scope>) {
            for (auto field : projection.fields())
                if (!allowed(field))
                    return std::unexpected(error{-1, -1, "projection field is not a grouping key", "select"});
            for (auto node : description.having) {
                using enum expression_op;
                if (node.operation != logical_and && node.operation != logical_or
                    && node.operation != logical_not && !allowed(node.expression()))
                    return std::unexpected(error{-1, -1, "HAVING field is not a grouping key", "select"});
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

template<class DB, class Projection, class Write>
result<std::vector<typename Projection::row_type>> collect_rows(
    DB& db, const Projection& projection, select_description description, Write& write)
{
    std::vector<typename Projection::row_type> rows;
    auto&& decoder = decoder_for(projection);
    auto read = [&](const auto& row) -> result<void> {
        auto value = decoder.decode(row);
        if (!value)
            return std::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_select(db, {description, write, read, rows});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return rows;
}

template<class DB, class Projection, class Write>
auto open_rows(DB& db, Projection&& projection,
               select_description description, Write& write)
{
    auto cursor = open_select(db, {description, write});
    using decoder = std::remove_cvref_t<decltype(decoder_for(projection))>;
    using row_type = typename std::remove_cvref_t<Projection>::row_type;
    using rows = result_set<row_type, typename decltype(cursor)::value_type, decoder>;
    if (!cursor)
        return result<rows>{std::unexpected(std::move(cursor.error()))};
    return result<rows>{std::in_place, std::move(*cursor), decoder_for(std::forward<Projection>(projection))};
}

// All modes borrow the description and writer only during synchronous dispatch.
template<retrieval Mode, class Scope, class Projection, class DB, class Visit>
auto run_select(DB& db, Projection&& projection, select_description description,
                std::int64_t limit, std::int64_t offset, Visit visit)
{
    auto write = [&](auto& writer) -> result<void> {
        result<void> status;
        int slot = 0;
        auto bind = [&](const auto& value) {
            if (!status)
                return;
            if (slot == std::numeric_limits<int>::max()) {
                status = std::unexpected(error{-1, -1, "too many parameters", "select"});
                return;
            }
            status = bind_value(writer, ++slot, value);
        };
        visit(bind);
        return status;
    };

    return validate_select<Scope>(projection, description, limit, offset).and_then([&] {
        // Backend metadata and the source array are borrowed for this call only.
        const auto sources = Scope::describe_sources(db);
        description.sources = sources;
        description.projection = projection.fields();
        if constexpr (Mode == retrieval::lazy)
            return open_rows(db, std::forward<Projection>(projection), description, write);
        else if constexpr (Mode == retrieval::batch)
            return collect_batch(db, projection, description, write);
        else
            return collect_rows(db, projection, description, write);
    });
}

template<retrieval Mode, class Projection, class DB, class Query>
auto execute_query(DB& db, const Query& query, Projection&& projection)
{
    auto [limit, offset] = query.paging();
    return run_select<Mode, typename Query::scope_type>(db, std::forward<Projection>(projection), query_shape(query),
        limit, offset, [&](auto& bind) { query.visit(bind); });
}

// A joined row needs an explicit projection. Only a single source can
// supply the implicit full entity.
template<class Query>
concept entity_query = (Query::scope_type::size == 1) && std::derived_from<Query,
    projectable<typename Query::entity_type, typename Query::role_type>>;

} // namespace detail

/// Run a SELECT synchronously and return a vector of owning results. Decoding failures discard partial output.
template<class DB, detail::entity_query Query>
[[nodiscard]] auto execute(DB& db, const Query& query)
{
    return detail::execute_query<detail::retrieval::eager>(
        db, query, detail::record_projection<typename Query::entity_type>{});
}

/// Run a SELECT synchronously and return a vector of owning results. Decoding failures discard partial output.
template<class DB, class Query, class Projection>
[[nodiscard]] auto execute(DB& db, const projected_query<Query, Projection>& query)
{
    return detail::execute_query<detail::retrieval::eager>(db, query.base, query.projection);
}

/// Collect a runtime projection in an owning batch. Views borrow from the batch.
template<class DB, class Query, class T, class Scope>
[[nodiscard]] auto execute_batch(DB& db, const projected_query<Query, detail::dynamic_projection<T, Scope>>& query)
{
    return detail::execute_query<detail::retrieval::batch>(db, query.base, query.projection);
}

/// Open a single-pass result set. Bound values are consumed during opening. Later reads and close can fail.
template<detail::cursor_backend DB, detail::entity_query Query>
[[nodiscard]] auto stream(DB& db, const Query& query)
{
    return detail::execute_query<detail::retrieval::lazy>(
        db, query, detail::record_projection<typename Query::entity_type>{});
}

/// Open a single-pass result set. Bound values are consumed during opening. Later reads and close can fail.
template<detail::cursor_backend DB, class Query, class Projection>
[[nodiscard]] auto stream(DB& db, const projected_query<Query, Projection>& query)
{
    return detail::execute_query<detail::retrieval::lazy>(db, query.base, query.projection);
}

/// Transfer the projection after successful opening when the query is disposable.
template<detail::cursor_backend DB, class Query, class Projection>
[[nodiscard]] auto stream(DB& db, projected_query<Query, Projection>&& query)
{
    return detail::execute_query<detail::retrieval::lazy>(db, query.base, std::move(query.projection));
}

} // namespace refql
