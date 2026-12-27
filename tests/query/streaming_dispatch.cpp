#include <refql/query.hpp>
#include "sequence.hpp"
#include "range.hpp"

#include <ranges>

namespace sequence {

template<class T>
refql::table_metadata describe_table(connection&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

template<class T>
refql::result<T> read_record(const reader& row)
{
    return T{row.value};
}

template<class T> requires std::same_as<T, std::int64_t>
refql::result<T> read_value(const reader& row, int)
{
    return row.value;
}

} // namespace sequence

struct tick
{
    std::int64_t value;
    explicit tick(std::int64_t n) : value(n) {}
    REFQL_COPY_PROTECTOR(tick);
    tick(tick&&) = default;
};

template<class DB>
concept can_stream = requires(DB& db) { refql::stream(db, refql::select<tick>().limit(1)); };

static_assert(can_stream<sequence::connection>);
static_assert(!can_stream<numbers::connection>); // M6 eager-only backend

int main()
{
    sequence::connection db;
    auto& stats = *db.stats;
    auto query = refql::select<tick>();
    auto count = refql::stream(db, query.project(refql::count())).value();
    if (count.next().value() != 5'000'000'000 || count.next().value())
        return 1;
    stats = {.fail_close = true};
    auto stopped = refql::for_each_view(db, query.project(refql::count()), [](std::int64_t) { return false; });
    if (stopped || stopped.error().code != 4 || stats.reads != 1 || stats.closes != 1)
        return 1;
    stats = {.fail_close = true};
    auto failed = refql::for_each_view(db, query.project(refql::count()), [](std::int64_t) -> refql::result<void> {
        return refql::unexpected(refql::error{5, 5, "visitor failed", "visit"});
    });
    if (failed || failed.error().code != 5 || stats.closes != 1)
        return 1;
    stats = {};
    if (refql::stream(db, query))
        return 1;
    {
        auto qualified = refql::select(refql::source<tick, struct clock_role>);
        auto rows = refql::stream(db, qualified.limit(1'000'000'000)).value();
        static_assert(std::ranges::input_range<decltype(rows)>);
        if (stats.reads || db.stats.use_count() != 2)
            return 1;
        for (auto&& item : rows) {
            if (item.value().value != 1)
                return 1;
            break;
        }
        if (stats.reads != 1)
            return 1;
        auto second = rows.next();
        if (!second || !*second || (**second).value != 2 || stats.reads != 2)
            return 1;
    }
    if (db.stats.use_count() != 1)
        return 1;

    stats = {.fail_close = true};
    auto early = refql::stream(db, query.limit(2)).value();
    auto failure = early.close();
    if (failure || failure.error().code != 4 || !early.close() || stats.closes != 1 || stats.reads)
        return 1;

    stats = {.fail_close = true};
    auto empty = refql::stream(db, query.limit(0)).value();
    auto end = empty.next();
    if (end || end.error().code != 4 || empty.next().value() || stats.closes != 1)
        return 1;

    stats = {.fail_on = 2, .fail_close = true};
    auto broken = refql::stream(db, query.limit(5)).value();
    auto it = broken.begin();
    if (it == broken.end() || !*it)
        return 1;
    ++it;
    if (it == broken.end() || *it || (*it).error().code != 3)
        return 1;
    ++it;
    return it == broken.end() && stats.reads == 2 && stats.closes == 1
        && db.stats.use_count() == 1 ? 0 : 1;
}
