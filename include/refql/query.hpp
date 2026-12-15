#pragma once

#include <limits>

#include <refql/operations.hpp>
#include <refql/query/dynamic_select.hpp>
#include <refql/result_set.hpp>

namespace refql {

namespace detail {

enum class retrieval { eager, lazy };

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

template<class Projection>
result<void> validate_select(const Projection& projection, std::int64_t limit, std::int64_t offset)
{
    if (limit < 0 || offset < 0)
        return std::unexpected(error{-1, -1, "limit or offset outside [0, INT64_MAX]", "select"});

    // An empty span means all columns to the backend. A moved-from runtime
    // selection must never silently turn into a full-entity query.
    if constexpr (std::same_as<Projection, dynamic_projection<typename Projection::entity_type>>) {
        if (projection.fields().empty())
            return std::unexpected(error{-1, -1, "empty projection", "select"});
    }
    return {};
}

template<class DB, class Projection, class Write>
result<std::vector<typename Projection::row_type>> collect_rows(
    DB& db, const Projection& projection, table_metadata table, select_description description, Write& write)
{
    std::vector<typename Projection::row_type> rows;
    auto read = [&](const auto& row) -> result<void> {
        auto value = projection.decode(row);
        if (!value)
            return std::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_select(db, {table, description, write, read});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return rows;
}

template<class DB, class Projection, class Write>
auto open_rows(DB& db, const Projection& projection, table_metadata table,
               select_description description, Write& write)
{
    auto cursor = open_select(db, {table, description, write});
    using rows = result_set<typename Projection::row_type, typename decltype(cursor)::value_type, Projection>;
    if (!cursor)
        return result<rows>{std::unexpected(std::move(cursor.error()))};
    return result<rows>{std::in_place, std::move(*cursor), projection};
}

// Both modes borrow the description and writer only during synchronous dispatch.
template<retrieval Mode, class Projection, class DB, class Visit>
auto run_select(DB& db, const Projection& projection, select_description description,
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

    return validate_select(projection, limit, offset).and_then([&] {
        auto table = describe_table(db, std::type_identity<typename Projection::entity_type>{});
        description.projection = projection.fields();
        if constexpr (Mode == retrieval::lazy)
            return open_rows(db, projection, table, description, write);
        else
            return collect_rows(db, projection, table, description, write);
    });
}

template<retrieval Mode, class Projection, class DB, class T, class P, bool Limit, bool Offset, class... Order>
auto execute_query(
    DB& db, const select_query<T, P, Limit, Offset, Order...>& query, const Projection& projection)
{
    return run_select<Mode>(db, projection, query.description, query.limit_count, query.offset_count,
        [&](auto& bind) {
            auto operand = [&](auto, const auto& value) { bind(value); };
            query.predicate.visit(operand);
            if constexpr (Limit)
                bind(query.limit_count);
            if constexpr (Offset)
                bind(query.offset_count);
        });
}

template<retrieval Mode, class Projection, class DB, class T>
auto execute_query(DB& db, const dynamic_select_query<T>& query, const Projection& projection)
{
    return run_select<Mode>(db, projection, query.description(), query.limit_count().value_or(0),
        query.offset_count().value_or(0), [&](auto& bind) { query.visit(bind); });
}

template<class Query>
concept entity_query = std::derived_from<Query, projectable<typename Query::entity_type>>;

} // namespace detail

template<class DB, detail::entity_query Query>
[[nodiscard]] auto execute(DB& db, const Query& query)
{
    return detail::execute_query<detail::retrieval::eager>(
        db, query, detail::record_projection<typename Query::entity_type>{});
}

template<class DB, class Query, class Projection>
[[nodiscard]] auto execute(DB& db, const projected_query<Query, Projection>& query)
{
    return detail::execute_query<detail::retrieval::eager>(db, query.base, query.projection);
}

template<detail::cursor_backend DB, detail::entity_query Query>
[[nodiscard]] auto stream(DB& db, const Query& query)
{
    return detail::execute_query<detail::retrieval::lazy>(
        db, query, detail::record_projection<typename Query::entity_type>{});
}

template<detail::cursor_backend DB, class Query, class Projection>
[[nodiscard]] auto stream(DB& db, const projected_query<Query, Projection>& query)
{
    return detail::execute_query<detail::retrieval::lazy>(db, query.base, query.projection);
}

} // namespace refql
