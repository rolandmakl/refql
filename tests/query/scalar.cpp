#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/relationships.hpp>

namespace {
using test::require;
struct sale {
    [[=refql::primary_key{}]] int id;
    int units;
    double price;
    std::optional<double> discount;
    std::string name;
    std::optional<std::string> alias;
    bool active;
};
struct note { [[=refql::primary_key{}]] [[=refql::foreign_key{^^sale::id}]] int sale_id; int score; };
struct summary { std::string label; double total; };
constexpr auto id = refql::field<^^sale::id>;
constexpr auto units = refql::field<^^sale::units>;
constexpr auto price = refql::field<^^sale::price>;
constexpr auto discount = refql::field<^^sale::discount>;
constexpr auto name = refql::field<^^sale::name>;
constexpr auto alias = refql::field<^^sale::alias>;
constexpr auto active = refql::field<^^sale::active>;
constexpr auto notes = refql::to_many(refql::relationship_of<^^note::sale_id>);
constexpr auto score = refql::field<^^note::score>;

void query_arena(driver::connection& db)
{
    auto build = [](std::pmr::memory_resource& arena, int minimum) {
        auto q = refql::dynamic_select<sale>(arena);
        q.where(units >= minimum).order_by(id.ascending());
        return q.project(refql::case_when(units > 0, units * id).otherwise(0));
    };
    // A prepared plan must own its snapshot even when the query's arena
    // has been released before the first execution.
    auto plan = [&] {
        std::pmr::monotonic_buffer_resource initial;
        return require(refql::prepare_select(db, build(initial, 0)));
    }();
    std::pmr::monotonic_buffer_resource query_storage, result_storage;
    auto q = build(query_storage, 0);
    CHECK((require(refql::execute(db, q)) == std::vector<int>{2, 20, 0}));
    auto rows = require(plan.execute(build(query_storage, 1), refql::pmr::memory_resource{result_storage}));
    CHECK(rows.get_allocator().resource() == &result_storage);
    CHECK((std::ranges::equal(rows, std::array{2, 20})));

    // Reuse a resolved subtree both on its own and inside a larger tree.
    // Interleaved CASE operands must keep their original binding order.
    auto base = refql::dynamic_select<sale>(query_storage);
    base.order_by(id.ascending());
    auto value = require(base.resolve_as<int>("units"));
    auto plus = require(require(require(base.resolve("units")).add(3)).as<int>());
    using predicate = refql::dynamic_predicate<sale>;
    auto mixed = predicate(id > 0) && predicate(units + 1 > 2)
              && predicate(id < 3) && predicate(units + 3 < 6);
    auto choose = refql::case_when(mixed, value + 1).otherwise(-1);
    auto projected = base.project(plus, (value + 1) * (plus - 1), choose);
    auto prepared = require(refql::prepare_select(db, projected));
    auto copy = projected;
    auto moved = std::move(copy);
    const std::vector<std::tuple<int, int, int>> expected{{5, 12, 3}, {13, 132, -1}, {3, 2, -1}};
    CHECK(require(prepared.execute(moved)) == expected);
    CHECK(require(refql::execute(db, projected)) == expected);

    // Both branches own operands. Reusing the right branch after composing
    // and binding it must preserve its original parameter positions.
    auto right = predicate(units == 10) || !predicate(id != 3);
    auto chain = predicate(id > 0);
    for (int i = 0; i < 16; ++i) chain = std::move(chain) && predicate(units >= -i);
    base.where(std::move(chain)).where(right);
    auto filtered = base.project(id);
    auto filter_plan = require(refql::prepare_select(db, filtered));
    CHECK((require(filter_plan.execute(filtered)) == std::vector<int>{2, 3}));
    auto reused = refql::dynamic_select<sale>().where(predicate(id < 3) && right).project(id);
    CHECK((require(refql::execute(db, reused)) == std::vector<int>{2}));
}

void totals(driver::connection& db)
{
    auto payable = price * refql::cast<double>(units) * (1.0 - refql::coalesce(discount, 0.0));
    auto label = refql::case_when(units >= 10, "bulk").when(payable >= 25., "standard").otherwise("sample");
    auto maybe = refql::case_when(active == true, name);
    auto q = refql::select<sale>().where(id > 0).where(payable >= 0.0)
        .order_by(payable.descending(), id.ascending()).limit(3)
        .project(id, payable, label, maybe, units / refql::nullif(units, 0));
    using row = std::tuple<int, double, std::string, std::optional<std::string>, std::optional<int>>;
    static_assert(std::same_as<decltype(q)::row_type, row>);
    std::vector<row> expected{{2, 75., "bulk", " Pear ", 1}, {1, 25., "standard", "Apple", 1}, {3, 0., "sample", {}, {}}};
    CHECK(require(refql::execute(db, q)) == expected);
    require(db.execute(R"(CREATE VIEW sale_totals AS SELECT id,
        price * CAST(units AS DOUBLE PRECISION) * (1.0 - COALESCE(discount, 0.0)) AS total,
        CASE WHEN units >= 10 THEN 'bulk'
             WHEN price * units * (1.0 - COALESCE(discount, 0.0)) >= 25 THEN 'standard'
             ELSE 'sample' END AS label,
        CASE WHEN active THEN name END AS display, units / NULLIF(units, 0) AS ratio FROM sale)"));
    struct sale_totals {
        int id;
        double total;
        std::string label;
        std::optional<std::string> display;
        std::optional<int> ratio;
    };
    constexpr auto total = refql::field<^^sale_totals::total>;
    constexpr auto key = refql::field<^^sale_totals::id>;
    auto reference = refql::select<sale_totals>().order_by(total.descending(), key.ascending())
        .project(key, total, refql::field<^^sale_totals::label>, refql::field<^^sale_totals::display>,
                 refql::field<^^sale_totals::ratio>);
    CHECK(require(refql::execute(db, reference)) == expected);
    auto plan = require(refql::prepare_select(db, q));
    CHECK(require(plan.execute(q)) == expected);
    auto cursor = require(plan.stream(q));
    for (const auto& r : expected)
        CHECK(*require(cursor.next()) == r);
    CHECK(!require(cursor.next()));
    auto missing = refql::select<sale>().where(refql::nullif(units, 0).is_null()).project(id);
    CHECK(require(refql::execute(db, missing)) == std::vector{3});

    auto linked = refql::case_when(refql::has(notes.where(score > 1)), "yes").otherwise("no");
    auto available = refql::select<sale>().where(linked == "yes").project(id, linked);
    CHECK((require(refql::execute(db, available)) == std::vector<std::tuple<int, std::string>>{{1, "yes"}}));
    auto flags = refql::select<sale>().order_by(id.ascending())
        .project(payable > 20., refql::coalesce(alias, name, "missing"), refql::nullif(active, false));
    CHECK((require(refql::execute(db, flags)).back() == std::tuple{false, std::string("Plum"), std::optional<bool>{}}));
}

void text(driver::connection& db)
{
    auto title = refql::upper(refql::trim(name));
    auto label = refql::concat(refql::substring(title, 1, 2), ":", refql::lower(refql::replace(title, "E", "X")));
    auto q = refql::select<sale>().where((refql::length(title) >= std::int64_t{4}) && (id > 0))
        .order_by(title.ascending()).project(label, refql::length(title), refql::substring(title, 2));
    using row = std::tuple<std::string, std::int64_t, std::string>;
    const std::vector<row> expected{{"AP:applx", 5, "PPLE"}, {"PE:pxar", 4, "EAR"}, {"PL:plum", 4, "LUM"}};
    CHECK(require(refql::execute(db, q)) == expected);
    int seen = 0;
    require(refql::for_each_view(db, q, [&](const auto& r) { CHECK(refql::own(r) == expected[seen++]); }));
    CHECK(seen == 3);
    auto nullable = refql::select<sale>().order_by(id.ascending()).project(refql::concat(alias, "!"));
    CHECK((require(refql::execute(db, nullable)) == std::vector<std::optional<std::string>>{{}, "P!", {}}));
}

void numbers(driver::connection& db, auto& tx)
{
    auto q = refql::select<sale>().where(id == 1).project(refql::abs(-units), refql::floor(price),
        refql::ceil(price), refql::round(price / 3., 2), refql::cast<int>(-price), refql::cast<float>(price),
        refql::cast<std::int64_t>(units), refql::cast<int>(discount));
    CHECK((require(refql::execute(db, q)).front() == std::tuple{2, 12., 13., 4.17, -12, 12.5f, std::int64_t{2}, std::optional<int>{}}));
    auto rounded = refql::round(refql::cast<float>(price / 3.), 1);
    CHECK(require(refql::execute(db, refql::select<sale>().where(id == 1).project(rounded))).front() == 4.2f);
    auto reject = [&](auto expr) {
        auto save = require(tx.make_savepoint());
        CHECK(!refql::execute(db, refql::select<sale>().project(expr)));
        require(save.rollback());
        require(save.commit());
    };
    reject(refql::cast<std::uint8_t>(units + 300));
    reject(refql::cast<std::int64_t>(price * 1e30));
    reject(refql::cast<unsigned>(-price));
}

void joins(driver::connection& db)
{
    auto joined = refql::select<sale>().left_join(refql::source<note>, refql::field<^^note::sale_id>);
    auto rated = refql::coalesce(score, 0);
    auto label = refql::case_when(score >= 2, name).otherwise("unknown");
    auto typed = joined.order_by(id.ascending()).project(rated, label);
    using row = std::tuple<int, std::string>;
    static_assert(std::same_as<decltype(typed)::row_type, row>);
    const std::vector<row> expected{{2, "Apple"}, {0, "unknown"}, {0, "unknown"}};
    CHECK(require(refql::execute(db, typed)) == expected);

    auto dynamic = joined.dynamic();
    CHECK(!dynamic.resolve_as<int>("score"));
    auto runtime = require(dynamic.resolve_as<std::optional<int>>("score"));
    dynamic.order_by(id.ascending());
    CHECK(require(refql::execute(db, dynamic.project(refql::coalesce(runtime, 0), label))) == expected);

    refql::dynamic_predicate<note> filter = (score + 1 > 2) && (score == 2);
    auto filtered = joined.where(filter).project(id);
    CHECK(require(refql::execute(db, filtered)) == std::vector{1});
}

void runtime(driver::connection& db)
{
    auto base = refql::dynamic_select<sale>();
    CHECK(!base.resolve_as<std::string>("alias"));
    CHECK(!base.resolve_as<bool>("name"));
    CHECK(!require(base.resolve("name")).cast<int>());
    auto flag = require(base.resolve_as<bool>("active"));
    auto cost = require(require(require(base.resolve("units")).add(1)).cast<double>());
    auto more = require(require(cost.add(0.5)).as<double>());
    auto nick = refql::lower(alias);
    base.where(!refql::nullif(flag, false).is_not_null() || (more > 0.));
    base.order_by(nick.ascending(), id.ascending());
    auto mixed = require(base.project(std::array{require(base.resolve("id"))}, more, nick));
    auto rows = require(refql::execute(db, mixed));
    CHECK(rows.size() == 3 && std::get<1>(rows[0]) == 3.5 && std::get<1>(rows[1]) == 1.5);
    CHECK(!std::get<2>(rows.front()) && std::get<2>(rows.back()) == "p");

    auto build = [](std::string suffix, int minimum, bool reverse, bool by_id = false) {
        auto q = refql::dynamic_select<sale>();
        auto n = require(q.resolve_as<std::string>("name"));
        auto a = require(q.resolve_as<std::optional<std::string>>("alias"));
        auto count = require(q.resolve("units"));
        auto amount = require(require(count.cast<double>()).as<double>());
        auto subtotal = amount * price;
        auto test = require(by_id ? q.resolve("id") : q.resolve("units"));
        auto text = refql::case_when(require(test.greater_equal(minimum)), refql::upper(n)).otherwise(n);
        auto display = refql::concat(text, std::string_view(suffix));
        q.where(id > 0);
        q.where((subtotal >= 25.) && (units <= 10));
        q.where(id < 4);
        if (reverse) q.order_by((subtotal + 1.).descending());
        else q.order_by((subtotal + 1.).ascending());
        q.order_by(id.ascending()).limit(2);
        auto selected = refql::coalesce(a, display);
        return q.project<summary>(refql::into<^^summary::label>(selected), refql::into<^^summary::total>(subtotal));
    };
    auto plan = require(refql::prepare_select(db, build("?", 3, false)));
    std::pmr::monotonic_buffer_resource arena;
    auto values = require(plan.execute(build("!'", 1, false), refql::pmr::memory_resource{arena}));
    CHECK(values.size() == 2 && values[0].label == "APPLE!'" && values[1].label == "P");
    CHECK(values[0].label.get_allocator().resource() == &arena);
    CHECK(!plan.execute(build("?", 3, true)));
    CHECK(!plan.execute(build("?", 3, false, true)));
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
    require(refql::create_table<sale>(db));
    require(refql::create_table<note>(db));
    require(refql::insert(db, sale{1, 2, 12.5, {}, "Apple", {}, true}));
    require(refql::insert(db, sale{2, 10, 10., 0.25, " Pear ", "P", true}));
    require(refql::insert(db, sale{3, 0, 9., {}, "Plum", {}, false}));
    require(refql::insert(db, note{1, 2}));
    query_arena(db);
    totals(db);
    text(db);
    numbers(db, tx);
    joins(db);
    runtime(db);
    require(tx.rollback());
}
