#ifndef REFQL_RELATIONSHIPS_H
#define REFQL_RELATIONSHIPS_H

#include <refql/query/relationship_load.hpp>
#include <refql/query/relationship_predicate.hpp>

namespace refql {

struct relationship_page
{
    std::size_t rows = 128;
};

namespace detail {

template<class S>
concept relationship_storage = std::same_as<S, ordinary_storage> || std::same_as<S, pmr::memory_resource>;

template<class Row>
struct move_row
{
    result<Row> decode(Row& value) const { return std::move(value); }
};

// Every root page finishes before its children execute. No native cursor
// remains active when another statement uses the same connection.
template<class Query, class H, class Memory>
struct hierarchy_cursor
{
    using rows = stored_rows<Query, Memory>;
    using row_type = typename rows::value_type;
    std::shared_ptr<relation_steps<H>> steps;
    Query query;
    Memory memory;
    std::int64_t width;
    std::int64_t remaining;
    std::int64_t offset;
    std::optional<rows> buffer;
    std::size_t index = 0;

    friend result<void> close_cursor(hierarchy_cursor& cursor)
    {
        cursor.buffer.reset();
        cursor.steps.reset();
        return {};
    }

    friend result<std::optional<row_type>> next_row(hierarchy_cursor& cursor)
    {
        if (!cursor.buffer || cursor.index == cursor.buffer->size()) {
            if (!cursor.remaining) return std::nullopt;
            cursor.buffer.reset();
            auto count = std::min(cursor.width, cursor.remaining);
            hierarchy_loader<H, Memory> loader{*cursor.steps, cursor.memory, {}};
            auto page = loader.run(cursor.query, count, cursor.offset);
            if (!page) return refql::unexpected(std::move(page.error()));
            if (page->empty()) return std::nullopt;
            cursor.remaining = std::cmp_less(page->size(), count) ? 0 : cursor.remaining - count;
            if (cursor.offset > std::numeric_limits<std::int64_t>::max() - count)
                cursor.remaining = 0;
            else
                cursor.offset += count;
            cursor.buffer.emplace(std::move(*page));
            cursor.index = 0;
        }
        return std::optional<row_type>{std::in_place, std::move((*cursor.buffer)[cursor.index++])};
    }
};

template<class Query, class H>
class hierarchy_plan
{
    std::shared_ptr<relation_steps<H>> steps_;

public:
    using row_type = typename Query::row_type;
    using query_type = Query;
    explicit hierarchy_plan(std::shared_ptr<relation_steps<H>> steps) : steps_(std::move(steps)) {}
    hierarchy_plan(const hierarchy_plan&) = delete;
    hierarchy_plan(hierarchy_plan&&) = default;

    template<relationship_storage S = ordinary_storage>
    [[nodiscard]] auto execute(const Query& q, S memory = {}, std::stop_token stop = {})
        -> result<stored_rows<Query, S>>
    {
        if (auto status = check_hierarchy(*steps_, q); !status)
            return refql::unexpected(std::move(status.error()));
        return hierarchy_loader<H, S>{*steps_, memory, stop}.run(q);
    }

    template<relationship_storage S = ordinary_storage>
    auto execute_stoppable(std::stop_token stop, const Query& query, S memory = {})
    {
        return execute(query, memory, stop);
    }

    template<relationship_storage S = ordinary_storage>
    [[nodiscard]] auto stream(Query query, S memory = {}, relationship_page page = {})
    {
        using cursor = hierarchy_cursor<Query, H, S>;
        using row = typename cursor::row_type;
        using output = result<result_set<row, cursor, move_row<row>>>;
        if (!steps_->front().page)
            return output(relation_error("streaming includes requires a root primary key"));
        if (!page.rows || !std::in_range<std::int64_t>(page.rows))
            return output(relation_error("invalid relationship page size"));
        if (auto ok = check_hierarchy(*steps_, query); !ok)
            return output(refql::unexpected(std::move(ok.error())));
        auto [limit, offset] = relation_base(query).paging();
        if (!steps_->front().clauses.limit) limit = std::numeric_limits<std::int64_t>::max();
        return output(std::in_place, cursor{steps_, std::move(query), memory,
            static_cast<std::int64_t>(page.rows), limit, offset, {}}, move_row<row>{});
    }

    [[nodiscard]] auto stream(Query query, relationship_page page)
    {
        return stream(std::move(query), ordinary_storage{}, page);
    }
};

template<hierarchy_query Q>
auto make_hierarchy(auto& db, const Q& q, relation_use use)
{
    using handle = typename decltype(prepare_select_handle(db, select_description{}))::value_type;
    auto steps = std::make_shared<relation_steps<handle>>();
    return prepare_hierarchy(db, q, *steps, use).transform([&] {
        return hierarchy_plan<Q, handle>(std::move(steps));
    });
}

} // namespace detail

template<detail::hierarchy_query Q>
[[nodiscard]] auto prepare_select(auto& db, const Q& q)
{
    return detail::make_hierarchy(db, q, detail::relation_use::prepared);
}

template<detail::hierarchy_query Q, detail::relationship_storage S = detail::ordinary_storage>
[[nodiscard]] auto execute(auto& db, const Q& q, S memory = {}, std::stop_token stop = {})
{
    return detail::make_hierarchy(db, q, detail::relation_use::immediate).and_then([&](auto&& plan) {
        return plan.execute(q, memory, stop);
    });
}

template<detail::hierarchy_query Q, detail::relationship_storage S = detail::ordinary_storage>
[[nodiscard]] auto stream(auto& db, Q q, S memory = {}, relationship_page page = {})
{
    return detail::make_hierarchy(db, q, detail::relation_use::streaming).and_then([&](auto&& plan) {
        return plan.stream(std::move(q), memory, page);
    });
}

template<detail::hierarchy_query Q>
[[nodiscard]] auto stream(auto& db, Q q, relationship_page page)
{
    return stream(db, std::move(q), detail::ordinary_storage{}, page);
}

} // namespace refql

#endif // REFQL_RELATIONSHIPS_H
