#ifndef REFQL_TEST_ANALYTICS_H
#define REFQL_TEST_ANALYTICS_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace analytics {

struct sale
{
    [[=refql::primary_key{}]] int id;
    int shop;
    std::optional<int> amount;
    std::string label;
};

constexpr auto id = refql::field<^^sale::id>;
constexpr auto shop = refql::field<^^sale::shop>;
constexpr auto amount = refql::field<^^sale::amount>;
constexpr auto label = refql::field<^^sale::label>;

struct total
{
    int shop;
    [[=refql::column{"sale count"}]] std::int64_t count;
};

constexpr auto stats = refql::cte<total, refql::tag<>>;
constexpr auto count = stats.column<^^total::count>();
constexpr auto store = stats.column<^^total::shop>();
constexpr auto recent = refql::cte<sale>;

struct number { int n; };

struct checked_input { std::uint8_t sample; };

struct [[=refql::sql_view{"sale_leaders"}]] leader { int id; };
constexpr auto sequence = refql::cte<number>;
constexpr auto n = sequence.column<^^number::n>();

template<class... Parts>
concept valid_with = requires(Parts... parts) { refql::with(parts...); };

template<class Expr>
concept selectable = requires(Expr expr) { refql::select<sale>().project(expr); };

template<class Expr>
concept windowable = requires(Expr expr) { expr.over(refql::window()); };

static_assert(!windowable<decltype(refql::count_distinct(id))>);
static_assert(!selectable<decltype(refql::rank().over(refql::window().partition_by(n)))>);
static_assert(!selectable<decltype(refql::lag(n).over(refql::window()))>);
static_assert(!selectable<decltype(refql::rank().over(refql::window().partition_by(shop, shop)))>);

void ctes(auto& db)
{
    using test::require;
    using refql::execute;
    auto filtered = refql::dynamic_select<sale>().where(id > 1);
    auto groups = refql::select(recent).group_by(shop).project<total>(
        refql::into<^^total::count>(refql::count()), refql::into<^^total::shop>(shop));
    auto outer = refql::dynamic_select(stats).where(count > 1).project(store, count);
    auto query = refql::with(recent.as(filtered), stats.as(groups), outer);
    auto rows = require(execute(db, query));
    CHECK((rows.size() == 1 && rows[0] == std::tuple{1, 2}));
    static_assert(!valid_with<decltype(stats.as(groups)), decltype(outer)>);
    static_assert(!valid_with<decltype(recent.as(filtered)), decltype(recent.as(filtered)), decltype(groups)>);
    CHECK(!execute(db, outer));
    CHECK(require(refql::exists(db, query)));
    auto plan = require(refql::prepare_select(db, query));
    CHECK(require(plan.execute(query)) == rows);
    auto changed = refql::dynamic_select<sale>().where(id > 2);
    CHECK(require(plan.execute(refql::with(recent.as(changed), stats.as(groups), outer))).empty());
    changed.where(shop == 1);
    CHECK(!plan.execute(refql::with(recent.as(changed), stats.as(groups), outer)));
    auto cursor = require(plan.stream(query));
    CHECK(require(cursor.next()).has_value());
    require(cursor.close());
    auto join = refql::select<sale>().inner_join(stats, shop == store).where(count == 2).project(id);
    CHECK(require(execute(db, refql::with(recent.as(filtered), stats.as(groups), join))).size() == 3);
    auto runtime = require(filtered.project(require(filtered.resolve("id")), require(filtered.resolve("shop")),
                                            require(filtered.resolve("amount")), require(filtered.resolve("label"))));
    auto def = require(recent.as(runtime));
    CHECK(require(execute(db, refql::with(def, refql::select(recent)))).size() == 3);
    CHECK(!recent.as(require(filtered.project(require(filtered.resolve("shop"))))));
    constexpr auto other = recent.alias<refql::tag<>>();
    auto a = recent.column<^^sale::id>();
    auto b = other.template column<^^sale::id>();
    auto pairs = refql::select(recent).inner_join(other, a < b).project(a, b);
    CHECK(require(execute(db, refql::with(def, pairs))).size() == 3);
    auto ids = refql::select(recent).where(id < 4).project(id);
    auto sub = refql::where_in(refql::select<sale>().where(shop == 1).project(id), id, ids);
    CHECK(require(execute(db, refql::with(def, refql::union_all(ids, sub)))).size() == 4);
    auto d = refql::dynamic_select(recent);
    auto fields = require(d.project(require(d.resolve("label"))));
    auto batch = refql::with(def, fields);
    auto prepared = require(refql::prepare_select(db, batch));
    CHECK(require(prepared.execute_batch(batch)).size() == 3);
    CHECK(require(refql::execute_batch(db, batch)).size() == 3);
    auto anchor = refql::select<sale>().where(id == 1).project<number>(refql::into<^^number::n>(id));
    auto step = refql::dynamic_select(sequence).where(n < 5).project<number>(refql::into<^^number::n>(n + 1));
    auto series = refql::with(sequence.recursive(anchor, step), refql::select(sequence).order_by(n.ascending()).project(n));
    CHECK(require(execute(db, series)) == (std::vector{1, 2, 3, 4, 5}));
    auto unique = refql::with(sequence.recursive(refql::union_distinct(anchor, step)),
                              refql::select(sequence).project(refql::count()));
    CHECK(require(refql::one(db, unique)) == 5);
}

struct ranked
{
    int id;
    std::int64_t position;
};

void windows(auto& db)
{
    using test::require;
    using refql::execute;
    auto partition = refql::window().partition_by(shop);
    auto order = partition.order_by(amount.descending(), id.ascending());
    auto peers = partition.order_by(amount.descending());
    auto q = refql::select<sale>().where(id > 0).order_by(id.ascending());
    auto ranks = q.project(id, refql::row_number().over(order), refql::rank().over(peers),
        refql::dense_rank().over(peers), refql::percent_rank().over(peers), refql::cume_dist().over(peers),
        refql::ntile(2).over(order));
    auto rows = require(execute(db, ranks));
    CHECK((rows.size() == 4 && rows[2] == std::tuple{3, 3, 2, 2, 0.5, 1.0, 2}));
    CHECK(std::get<1>(rows[3]) == 1);

    auto moving = order.rows_between(refql::preceding(1), refql::current_row);
    auto totals = q.project(refql::count().over(partition), refql::count(amount).over(partition),
        refql::avg(amount).over(moving), refql::sum(amount).over(moving),
        refql::min(amount).over(moving), refql::max(amount).over(moving));
    auto computed = require(execute(db, totals));
    CHECK((computed[1] == std::tuple{3, 3, 25.0, 50, 20, 30}));
    CHECK(std::get<0>(computed[3]) == 1 && std::get<1>(computed[3]) == 0 && !std::get<2>(computed[3]));

    auto frame = order.rows_between(refql::unbounded_preceding, refql::unbounded_following);
    auto navigation = q.project(refql::lag(label).over(order), refql::lead(amount, 2).over(order),
        refql::first_value(id).over(frame), refql::last_value(id).over(frame), refql::nth_value(id, 2).over(frame));
    auto values = require(execute(db, navigation));
    CHECK(!std::get<0>(values[0]) && std::get<1>(values[0]) == 20);
    CHECK(std::get<0>(values[1]) == "a" && !std::get<1>(values[1]));
    CHECK(std::get<2>(values[1]) == 1 && std::get<3>(values[1]) == 3 && std::get<4>(values[1]) == 2);
    CHECK(!std::get<4>(values[3]));
    CHECK(!execute(db, q.project(refql::ntile(0).over(order))));
    CHECK(!execute(db, q.project(refql::lag(label, -1).over(order))));
    CHECK(!execute(db, q.project(refql::nth_value(label, 0).over(order))));
    auto invalid = order.rows_between(refql::following(1), refql::preceding(1));
    CHECK(!execute(db, q.project(refql::sum(id).over(invalid))));

    auto dynamic = q.dynamic();
    auto w = refql::dynamic_window(dynamic);
    w.partition_by(require(dynamic.resolve("shop")));
    w.order_by(require(dynamic.resolve("amount")).descending(), id.ascending());
    auto run = [&](auto spec, int offset) {
        return dynamic.project(refql::lag(label, offset).over(spec), id + 5,
            refql::sum(amount).over(auto(spec).rows_between(refql::preceding(offset), refql::following(1))));
    };
    auto plan = require(refql::prepare_select(db, run(w, 1)));
    auto data = require(plan.execute(run(w, 2)));
    CHECK((data[2] == std::tuple{"a", 8, 70}));
    CHECK(data == require(execute(db, run(w, 2))));
    auto altered = refql::dynamic_window(dynamic).partition_by(shop).order_by(id.ascending());
    CHECK(!plan.execute(run(altered, 1)));
    auto duplicate = refql::dynamic_window(dynamic).partition_by(shop, shop);
    CHECK(!execute(db, dynamic.project(refql::rank().over(duplicate))));

    auto chosen = require(dynamic.resolve("label"));
    auto mixed = require(dynamic.project(std::array{chosen}, refql::row_number().over(w)));
    auto mixed_rows = require(execute(db, mixed));
    CHECK(require(std::get<0>(mixed_rows[1]).get(label)) == "b" && std::get<1>(mixed_rows[1]) == 2);
    auto g = refql::dynamic_select<sale>();
    auto by_store = require(g.group_by(require(g.resolve("shop"))));
    auto sorted = refql::dynamic_window(g).order_by(shop.ascending());
    auto grouped = by_store.order_by(shop.ascending()).project(refql::group_keys, refql::count(),
                                                               refql::rank().over(sorted));
    auto summaries = require(execute(db, grouped));
    CHECK(std::get<1>(summaries[0]) == 3 && std::get<2>(summaries[1]) == 2);
    CHECK(!execute(db, by_store.project(refql::row_number().over(w))));
    constexpr auto top = refql::cte<ranked>;
    auto ranking = dynamic.project<ranked>(refql::into<^^ranked::position>(refql::row_number().over(w)),
                                          refql::into<^^ranked::id>(id));
    auto position = top.column<^^ranked::position>();
    auto key = top.column<^^ranked::id>();
    auto best = refql::with(top.as(ranking), refql::select(top).where(position == 1).order_by(key.ascending()).project(key));
    auto winners = require(execute(db, best));
    CHECK(winners == (std::vector{1, 4}));
    require(db.execute(R"(CREATE VIEW sale_leaders AS
        WITH ranked_sales AS (
            SELECT id, ROW_NUMBER() OVER (PARTITION BY shop ORDER BY amount DESC, id ASC) AS pos
            FROM sale WHERE id > 0
        )
        SELECT id FROM ranked_sales WHERE pos = 1)"));
    constexpr auto leader_id = refql::field<^^leader::id>;
    CHECK(winners == require(execute(db, refql::select<leader>().order_by(leader_id.ascending()).project(leader_id))));
    auto distances = [&](int offset) {
        auto recent_sales = refql::select(recent).order_by(id.ascending());
        return refql::with(recent.as(q), recent_sales.project(refql::lag(label, offset).over(order)));
    };
    auto offsets = require(refql::prepare_select(db, distances(1)));
    CHECK(require(offsets.execute(distances(2))) == require(execute(db, distances(2))));
    CHECK(!offsets.execute(distances(-1)));
    auto first = refql::with(top.as(ranking), refql::select(top).where(position == 1).project(key));
    auto source = refql::where_in(refql::select<sale>().order_by(id.ascending()).project(label), id, first);
    auto prepared = require(refql::prepare_select(db, source));
    std::string labels;
    require(prepared.for_each_view(source, [&](std::string_view text) { labels += text; }));
    CHECK(labels == "ad");
    auto borrowed = q.project(refql::lag(label).over(order));
    int present = 0;
    require(refql::for_each_view(db, borrowed, [&](std::optional<std::string_view> text) {
        if (text)
            ++present;
    }));
    CHECK(present == 2);
    require(refql::create_table<ranked>(db));
    auto output = refql::with(top.as(ranking), refql::select(top));
    CHECK(require(execute(db, refql::insert_select<ranked>(output))) == 4);
    CHECK(require(refql::one(db, refql::select<ranked>().project(refql::count()))) == 4);
}

void run(auto& db)
{
    using test::require;
    auto tx = require(db.begin_transaction());
    require(refql::create_table<sale>(db));
    require(refql::insert(db, sale{1, 1, 30, "a"}));
    require(refql::insert(db, sale{2, 1, 20, "b"}));
    require(refql::insert(db, sale{3, 1, 20, "c"}));
    require(refql::insert(db, sale{4, 2, {}, "d"}));
    ctes(db);
    windows(db);
    // Both physical integer types can hold -1. A window sum must still
    // validate each mapped uint8_t input before the aggregate hides it.
    require(refql::create_table<checked_input>(db));
    require(db.execute("INSERT INTO checked_input VALUES (-1), (10)"));
    auto sample = refql::field<^^checked_input::sample>;
    auto malformed = refql::select<checked_input>().project(refql::sum(sample).over(refql::window()));
    CHECK(!refql::execute(db, malformed));
    require(tx.rollback());
}

} // namespace analytics

#endif // REFQL_TEST_ANALYTICS_H
