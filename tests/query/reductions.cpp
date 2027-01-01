#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/pmr.hpp>

namespace {
using test::require;
struct entry
{
    [[=refql::primary_key{}]] int id;
    std::string name;
    int units;
    std::optional<int> price;
};
constexpr auto id = refql::field<^^entry::id>;
constexpr auto name = refql::field<^^entry::name>;
constexpr auto units = refql::field<^^entry::units>;
constexpr auto price = refql::field<^^entry::price>;
using total_type = std::optional<std::int64_t>;

void grouping(driver::connection& db)
{
    auto bucket = units % 2;
    auto total = refql::sum(units * refql::coalesce(price, 0)).filter(id > 0);
    auto q = refql::select<entry>().where(id <= 4).group_by(bucket)
        .having(bucket >= 0).having(total >= 1).order_by(bucket.descending())
        .limit(2).project(bucket, total, refql::count().filter(price.is_not_null()));
    using row = std::tuple<int, total_type, std::int64_t>;
    static_assert(std::same_as<decltype(q)::row_type, row>);
    const std::vector<row> expected{{1, 10, 1}, {0, 60, 2}};
    CHECK(require(refql::execute(db, q)) == expected);
    auto plan = require(refql::prepare_select(db, q));
    CHECK(require(plan.execute(q)) == expected);
    require(db.execute(R"(CREATE VIEW grouped_entries AS SELECT units % 2 AS bucket,
        SUM(units * COALESCE(price, 0)) FILTER (WHERE id > 0) AS total,
        COUNT(*) FILTER (WHERE price IS NOT NULL) AS priced FROM entry WHERE id <= 4
        GROUP BY units % 2 HAVING units % 2 >= 0 AND
        SUM(units * COALESCE(price, 0)) FILTER (WHERE id > 0) >= 1 ORDER BY bucket DESC LIMIT 2)"));
    struct grouped_entries { int bucket; total_type total; std::int64_t priced; };
    auto reference = refql::select<grouped_entries>().order_by(refql::field<^^grouped_entries::bucket>.descending())
        .project(refql::field<^^grouped_entries::bucket>, refql::field<^^grouped_entries::total>,
                 refql::field<^^grouped_entries::priced>);
    CHECK(require(refql::execute(db, reference)) == expected);
    auto duplicate = refql::select<entry>().group_by(bucket, bucket).project(refql::count());
    CHECK(!refql::execute(db, duplicate));
    auto bad = refql::select<entry>().group_by(bucket).project(units % 3);
    CHECK(!refql::execute(db, bad));

    auto build = [](int divisor, int minimum) {
        auto query = refql::dynamic_select<entry>();
        auto x = require(query.resolve_as<int>("units"));
        auto key = x % divisor;
        auto total = refql::sum(x + 1).filter(x >= minimum);
        return query.group_by(key).having(total.is_not_null()).order_by(total.descending()).project(key, total);
    };
    auto prepared = require(refql::prepare_select(db, build(2, 1)));
    using pair = std::tuple<int, total_type>;
    CHECK((require(prepared.execute(build(3, 2))) == std::vector<pair>{{1,5}, {0,4}, {2,3}}));
}

void key_shapes(driver::connection& db)
{
    auto key = refql::case_when(units <= 2, "early").otherwise("late");
    auto priced = refql::count().filter(price.is_not_null());
    struct summary { std::string label; std::int64_t count; };
    auto named = refql::select<entry>().order_by(key.ascending()).group_by(key)
        .having((priced >= 1) && (refql::count() > 0))
        .project<summary>(refql::into<^^summary::label>(key), refql::into<^^summary::count>(priced));
    std::pmr::monotonic_buffer_resource arena;
    auto values = require(refql::execute(db, named, refql::pmr::memory_resource{arena}));
    CHECK(values.size() == 2 && values[0].label == "early" && values[0].count == 2);
    CHECK(values[1].label == "late" && values[1].count == 1);
    CHECK(values[0].label.get_allocator().resource() == &arena);

    auto dynamic = refql::dynamic_select<entry>();
    auto x = require(dynamic.resolve_as<int>("units"));
    auto runtime = require(dynamic.group_by(require(dynamic.resolve("units"))));
    refql::dynamic_predicate<entry> condition = (x + 1 > 2) && (units < 4);
    auto rows = runtime.having(condition).having(refql::count() > 0)
        .order_by((x + 1).ascending()).project(refql::group_keys, refql::sum(x + 1).filter(id > 0));
    auto results = require(refql::execute(db, rows));
    CHECK(results.size() == 2 && std::get<1>(results[0]) == 3 && std::get<1>(results[1]) == 4);

    auto key_field = require(dynamic.resolve("units"));
    auto alternatives = require(key_field.equal(1)) || require(key_field.equal(3));
    auto filtered = runtime.having(condition).having(refql::count() > 0).having(alternatives)
        .project(refql::sum(x + 1));
    CHECK((require(refql::execute(db, filtered)) == std::vector<total_type>{4}));

    auto by = [&](std::string_view column) {
        auto expr = require(dynamic.resolve_as<int>(column)) % 2;
        return dynamic.group_by(expr).project(expr, refql::count());
    };
    auto plan = require(refql::prepare_select(db, by("units")));
    CHECK(!plan.execute(by("id")));
    auto real = refql::floor(refql::cast<double>(units) / 2.0);
    auto groups = refql::select<entry>().group_by(real).order_by(real.ascending()).project(real, refql::count());
    CHECK(require(refql::execute(db, groups)).size() == 3);
}

void aggregates(driver::connection& db)
{
    auto eligible = refql::coalesce(price, 0) > 0;
    auto q = refql::select<entry>().project(refql::count().filter(eligible),
        refql::count_distinct(refql::lower(name)), refql::sum(price).filter(id == 3),
        refql::avg(units + 1).filter(eligible), refql::min(refql::lower(name)),
        refql::max(units * 2), refql::count(price + 1));
    auto row = require(refql::execute(db, q)).front();
    auto none = refql::select<entry>().where(id < 0).project(
        refql::sum(units + 1), refql::count().filter(id > 0), refql::avg(units).filter(id > 2));
    CHECK((require(refql::execute(db, none)).front() == std::tuple{total_type{}, std::int64_t{0}, std::optional<double>{}}));
    auto safe = refql::select<entry>().project(refql::sum(10 / (units - 1)).filter(units > 1));
    CHECK(require(refql::execute(db, safe)).front() == 18);
    CHECK(std::get<0>(row) == 3 && std::get<1>(row) == 2 && !std::get<2>(row));
    CHECK(std::get<3>(row) == 10. / 3 && std::get<4>(row) == "a");
    CHECK(std::get<5>(row) == 8 && std::get<6>(row) == 3);
    std::pmr::monotonic_buffer_resource arena;
    auto values = require(refql::execute(db, q, refql::pmr::memory_resource{arena}));
    CHECK(std::get<4>(values.front())->get_allocator().resource() == &arena);
}

void windows(driver::connection& db)
{
    auto w = refql::window().order_by(id.ascending());
    auto running = refql::sum(units + 1).filter(id > 1).over(w.rows_between(refql::preceding(1), refql::current_row));
    auto q = refql::select<entry>().order_by(id.ascending()).project(id, running, refql::lag(units * 2).over(w));
    using row = std::tuple<int, total_type, std::optional<int>>;
    const std::vector<row> expected{{1, {}, {}}, {2, 3, 2}, {3, 7, 4}, {4, 9, 6}};
    CHECK(require(refql::execute(db, q)) == expected);

    auto ranked = refql::window().partition_by(refql::lower(name)).order_by((units + 2).descending());
    auto ranks = refql::select<entry>().order_by(id.ascending())
        .project(refql::row_number().over(ranked), refql::first_value(units + 3).over(ranked));
    using rank = std::tuple<std::int64_t, std::optional<int>>;
    const std::vector<rank> wanted{{2, 6}, {2, 7}, {1, 6}, {1, 7}};
    CHECK(require(refql::execute(db, ranks)) == wanted);

    auto build = [](int divisor, bool reverse) {
        auto q = refql::dynamic_select<entry>();
        auto x = require(q.resolve_as<int>("units"));
        auto spec = refql::dynamic_window(q);
        if (reverse) spec.order_by((x + 1).descending());
        else spec.order_by((x + 1).ascending());
        spec.partition_by(x % divisor);
        return q.order_by(id.ascending()).project(refql::row_number().over(spec),
            refql::first_value(x + 3).over(spec));
    };
    auto plan = require(refql::prepare_select(db, build(3, true)));
    CHECK(require(plan.execute(build(2, true))) == wanted);
    CHECK(!plan.execute(build(2, false)));
}

} // namespace

int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    require(refql::create_table<entry>(db));
    require(refql::insert(db, entry{1, "A", 1, 10}));
    require(refql::insert(db, entry{2, "B", 2, 10}));
    require(refql::insert(db, entry{3, "a", 3, {}}));
    require(refql::insert(db, entry{4, "b", 4, 10}));
    grouping(db);
    key_shapes(db);
    aggregates(db);
    windows(db);
    require(tx.rollback());
}
