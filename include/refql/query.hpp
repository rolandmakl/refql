#pragma once

#include <limits>

#include <refql/operations.hpp>
#include <refql/query/dynamic_select.hpp>

namespace refql {

namespace detail {

// Both builders borrow their description and values for one synchronous call.
template<class T, class DB, class Visit>
result<std::vector<T>> run_select(DB& db, select_description description,
                                  std::int64_t limit, std::int64_t offset, Visit visit)
{
    if (limit < 0 || offset < 0)
        return std::unexpected(error{-1, -1, "limit or offset outside [0, INT64_MAX]", "select"});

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

    std::vector<T> rows;
    auto read = [&](const auto& row) -> result<void> {
        auto value = read_record<T>(row);
        if (!value)
            return std::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_select(db, {describe_table(db, std::type_identity<T>{}),
                                      description, write, read});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return rows;
}

} // namespace detail

template<class DB, class T, class P, bool Limit, bool Offset, class... Order>
[[nodiscard]] result<std::vector<T>> execute(
    DB& db, const select_query<T, P, Limit, Offset, Order...>& query)
{
    return detail::run_select<T>(db, query.description, query.limit_count, query.offset_count,
        [&](auto& bind) {
            auto operand = [&](auto, const auto& value) { bind(value); };
            query.predicate.visit(operand);
            if constexpr (Limit)
                bind(query.limit_count);
            if constexpr (Offset)
                bind(query.offset_count);
        });
}

template<class DB, class T>
[[nodiscard]] result<std::vector<T>> execute(DB& db, const dynamic_select_query<T>& query)
{
    return detail::run_select<T>(db, query.description(), query.limit_count().value_or(0),
        query.offset_count().value_or(0), [&](auto& bind) { query.visit(bind); });
}

} // namespace refql
