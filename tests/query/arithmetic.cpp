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
#include <refql/tag.hpp>

namespace {
using test::require;
struct sample
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"a\"b"}]] int units;
    int factor;
    std::optional<int> adjustment;
    double price;
    std::uint8_t channel;
    std::string name;
};

struct summary { std::string name; std::optional<int> total; };
constexpr auto id = refql::field<^^sample::id>;
constexpr auto units = refql::field<^^sample::units>;
constexpr auto factor = refql::field<^^sample::factor>;
constexpr auto adjustment = refql::field<^^sample::adjustment>;
constexpr auto price = refql::field<^^sample::price>;
constexpr auto channel = refql::field<^^sample::channel>;
constexpr auto name = refql::field<^^sample::name>;

void typed(driver::connection& db)
{
    auto base = refql::select<sample>().order_by(id.ascending());
    auto q = base.where(id >= 1).limit(2).project(
        id, (units + 2) * (factor - 1), 50 - (units - 1), -(units * 2) % 5,
        100 / (units + 1), 2.0 * (price - 1.0), (units + adjustment) * 3);
    using row = std::tuple<int, int, int, int, int, double, std::optional<int>>;
    static_assert(std::same_as<decltype(q)::row_type, row>);
    std::vector<row> expected{{1, 21, 46, 0, 16, 5., 21}, {2, 9, 44, -4, 12, 8., std::nullopt}};
    CHECK(require(refql::execute(db, q)) == expected);
    require(db.execute(R"(CREATE VIEW reference_values AS SELECT id,
        ("a""b" + 2) * (factor - 1) AS product, 50 - ("a""b" - 1) AS difference,
        -("a""b" * 2) % 5 AS remainder, 100 / ("a""b" + 1) AS ratio,
        2.0 * (price - 1.0) AS amount, ("a""b" + adjustment) * 3 AS adjusted
        FROM sample WHERE id >= 1)"));
    struct reference_values {
        int id, product, difference, remainder, ratio;
        double amount;
        std::optional<int> adjusted;
    };
    constexpr auto key = refql::field<^^reference_values::id>;
    auto reference = refql::select<reference_values>().order_by(key.ascending()).project(
        key, refql::field<^^reference_values::product>, refql::field<^^reference_values::difference>,
        refql::field<^^reference_values::remainder>, refql::field<^^reference_values::ratio>,
        refql::field<^^reference_values::amount>, refql::field<^^reference_values::adjusted>);
    CHECK(require(refql::execute(db, reference)) == expected);
    auto plan = require(refql::prepare_select(db, q));
    CHECK(require(plan.execute(q)) == expected);
    auto stream = require(plan.stream(q));
    for (const auto& r : expected)
        CHECK(*require(stream.next()) == r);
    CHECK(!require(stream.next()));
    auto sibling = base.project((units + 1) * 2, (units + 1) * 3);
    CHECK(require(refql::execute(db, sibling)).front() == std::tuple(12,18));
    auto narrow = base.project((channel + std::uint8_t{1}) * std::uint8_t{2});
    CHECK(require(refql::execute(db, narrow)).front() == 12);
}

void runtime(driver::connection& db)
{
    auto q = refql::dynamic_select<sample>();
    q.where(id > 0).order_by(id.ascending());
    CHECK(!q.resolve_as<int>("a\"b OR 1=1"));
    CHECK(!q.resolve_as<double>("factor"));
    CHECK(!q.resolve_as<int>("adjustment"));
    CHECK(!q.resolve_as<std::optional<int>>("factor"));
    auto u = require(q.resolve_as<int>("a\"b"));
    auto a = require(q.resolve_as<std::optional<int>>("adjustment"));
    auto f = require(q.resolve("factor"));
    auto x = require(q.resolve("a\"b"));
    auto y = require(q.resolve("adjustment"));
    auto p = require(q.resolve("price"));
    CHECK(!x.multiply(p));
    CHECK(!p.modulo(2.0));
    CHECK(!x.add(1.25));
    CHECK(!require(q.resolve("name")).subtract(1));
    CHECK(!require(q.resolve("channel")).negate());
    auto negative = require(require(x.negate()).divide(f));
    auto remainder = require(require(x.modulo(3)).add(4));
    auto divided = q.project(require(negative.as<int>()), require(remainder.as<int>()));
    CHECK((require(refql::execute(db, divided)) == std::vector<std::tuple<int,int>>{{-1,6},{-3,5}}));
    auto value = require(require(x.add(y)).multiply(f));
    CHECK(!value.as<int>());
    auto checked = require(value.as<std::optional<int>>());
    auto expression = (u + a) * factor;
    auto values = q.project(expression, checked, 40 - u, -(u % 4));
    using row = std::tuple<std::optional<int>, std::optional<int>, int, int>;
    CHECK((require(refql::execute(db, values)) == std::vector<row>{{28,28,35,-1},{{},{},33,-3}}));

    auto build = [&](auto field, bool subtract, int n) {
        auto expr = require(subtract ? field.subtract(n) : field.add(n));
        return q.project(require(require(expr.multiply(2)).template as<int>()));
    };
    auto plan = require(refql::prepare_select(db, build(x, false, 1)));
    CHECK(!plan.execute(build(f, false, 1)));
    CHECK(!plan.execute(build(x, true, 1)));
    CHECK((require(plan.execute(build(x, false, 5))) == std::vector{20,24}));

    std::pmr::monotonic_buffer_resource arena;
    refql::pmr::memory_resource memory{arena};
    auto named = q.project<summary>(refql::into<^^summary::name>(name), refql::into<^^summary::total>(checked));
    auto results = require(refql::execute(db, named, memory));
    CHECK(results.get_allocator().resource() == &arena);
    CHECK(results[0].name.get_allocator().resource() == &arena);
    CHECK(results[0].total == 28 && !results[1].total);
    auto mixed = require(q.project(std::array{f}, expression));
    auto rows = require(refql::execute(db, mixed, memory));
    CHECK(std::get<1>(rows.front()) == 28 && !std::get<1>(rows.back()));
}

void joins(driver::connection& db)
{
    constexpr auto left = refql::source<sample, refql::tag<>>;
    constexpr auto right = refql::source<sample, refql::tag<>>;
    constexpr auto key = left.column<^^sample::id>();
    constexpr auto factor_key = left.column<^^sample::factor>();
    constexpr auto rhs = right.column<^^sample::units>();
    auto q = refql::select(left).left_join(right, factor_key == right.column<^^sample::id>())
        .order_by(key.ascending());
    CHECK(!q.resolve_as<int>(right, "a\"b"));
    CHECK(!q.resolve_as<std::optional<int>>("a\"b"));
    auto runtime = require(q.resolve_as<std::optional<int>>(right, "a\"b"));
    auto query = q.project((rhs + 1) * key, (runtime + 1) * key);
    using pair = std::tuple<std::optional<int>, std::optional<int>>;
    static_assert(std::same_as<decltype(query)::row_type, pair>);
    const std::vector<pair> expected{{{},{}},{16,16}};
    CHECK(require(refql::execute(db, query)) == expected);
    CHECK(require(refql::execute(db, q.dynamic().project((rhs + 1) * key, (runtime + 1) * key))) == expected);
}

void errors(driver::connection& db, auto& tx)
{
    auto fails = [&](auto expr) {
        auto save = require(tx.make_savepoint());
        CHECK(!refql::execute(db, refql::select<sample>().project(expr)));
        require(save.rollback());
        require(save.commit());
    };
    // Each final value would fit if the intermediate step were unchecked.
    fails((channel - std::uint8_t{10}) + std::uint8_t{10});
    fails((units + std::numeric_limits<int>::max()) - units);
    fails((price * std::numeric_limits<double>::max()) / price);
    fails(1 / (factor - 4));
    fails(units % (factor - 2));
    fails(units / refql::coalesce(adjustment, 0));
    fails(units % refql::nullif(factor - 2, 1));
    fails(units / refql::case_when(id == 1, 0).otherwise(1));
    fails(refql::coalesce(adjustment, (units + std::numeric_limits<int>::max()) - units));

    // Do not move checks out of the selected CASE or COALESCE branch.
    auto invalid = units / (factor - 4);
    auto lazy = refql::dynamic_select<sample>().where(id == 1).project(
        refql::case_when(units > 0, units).otherwise(invalid),
        refql::coalesce(adjustment, invalid), units / refql::nullif(factor, 4));
    CHECK((require(refql::execute(db, lazy)) == std::vector<std::tuple<int, int, std::optional<int>>>{{5, 2, {}}}));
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
    require(refql::create_table<sample>(db));
    require(refql::insert(db, sample{1,5,4,2,3.5,5,"one"}));
    require(refql::insert(db, sample{2,7,2,{},5.,9,"two"}));
    typed(db);
    runtime(db);
    joins(db);
    errors(db, tx);
    require(tx.rollback());
}
