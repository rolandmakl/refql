#include "sequence.hpp"

namespace sequence {

refql::result<void> bind_value(writer& out, int index, std::int64_t value)
{
    if (index != 1)
        return refql::unexpected(refql::error{1, 1, "unexpected parameter", "bind"});
    out.limit = value;
    return {};
}

refql::result<cursor> open_select(connection& db, refql::open_select_request<writer> request)
{
    const auto& q = request.query;
    if (!q.grouping.empty() || !q.having.empty())
        return refql::unexpected(refql::error{2, 2, "grouping unsupported", "open"});
    // A virtual sequence supplies a count beyond the 32-bit range without
    // materializing its elements. This backend has no eager operation.
    if (q.projection.size() == 1 && q.projection.front().aggregate == refql::aggregate_kind::count_rows
        && q.sources.size() == 1 && q.joins.empty() && q.predicate.empty()
        && !q.has_limit && !q.has_offset && q.ordering.empty()) {
        writer out;
        if (auto bound = request.write(out); !bound)
            return refql::unexpected(std::move(bound.error()));
        constexpr std::int64_t size = 5'000'000'000;
        return cursor{db.stats, size, size - 1};
    }
    if (!q.joins.empty() || !q.has_limit || q.has_offset || !q.ordering.empty() || !q.predicate.empty()
        || !q.projection.empty() || q.sources.size() != 1 || q.sources.front().table.columns.size() != 1)
        return refql::unexpected(refql::error{2, 2, "unsupported shape", "open"});

    writer out;
    if (auto bound = request.write(out); !bound)
        return refql::unexpected(std::move(bound.error()));
    return cursor{db.stats, out.limit};
}

refql::result<std::optional<reader>> next_row(cursor& input)
{
    if (++input.stats->reads == input.stats->fail_on)
        return refql::unexpected(refql::error{3, 3, "read failed", "next"});
    if (input.position == input.limit)
        return std::nullopt;
    return reader{++input.position};
}

refql::result<void> close_cursor(cursor& input)
{
    ++input.stats->closes;
    if (input.stats->fail_close)
        return refql::unexpected(refql::error{4, 4, "cleanup failed", "close"});
    return {};
}

} // namespace sequence
