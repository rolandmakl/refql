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
#include <random>

namespace {
using test::require;
using euro = refql::money<struct EUR, 2>;
using dollar = refql::money<struct USD, 2>;
using rate = refql::decimal<4>;
using refql::rounding;
constexpr euro cents(std::int64_t n) { return euro::from_minor(n); }
constexpr auto lo = std::numeric_limits<std::int64_t>::min();
constexpr auto hi = std::numeric_limits<std::int64_t>::max();

struct invoice
{
    [[=refql::primary_key{}]] int id;
    euro net;
    rate tax;
    std::optional<euro> discount;
    dollar foreign_amount;
};

constexpr auto id = refql::field<^^invoice::id>;
constexpr auto net = refql::field<^^invoice::net>;
constexpr auto tax = refql::field<^^invoice::tax>;
constexpr auto discount = refql::field<^^invoice::discount>;
constexpr auto foreign_amount = refql::field<^^invoice::foreign_amount>;

template<class L, class R> concept plus = requires(L a, R b) { a+b; };
template<class L, class R> concept product = requires(L a, R b) { a*b; };
template<class L, class R> concept quotient = requires(L a, R b) { refql::divide<2>(a,b); };
static_assert(!plus<decltype(net), decltype(foreign_amount)>);
static_assert(!plus<decltype(net), double> && !product<decltype(net), euro>);
static_assert(!quotient<decltype(net), dollar> && !quotient<decltype(tax), euro>);
static_assert(std::same_as<decltype(net * tax)::value_type, refql::money<EUR, 6>>);
static_assert(std::same_as<decltype(refql::divide<3>(net, net))::value_type, refql::decimal<3>>);

struct totals
{
    [[=refql::primary_key{}]] int id;
    euro base;
    [[=refql::default_value{euro::from_minor(50)}]] euro fee;
    [[=refql::generated_column{refql::schema_expr<[] {
        return refql::field<^^totals::base> + refql::field<^^totals::fee>;
    }>}]] euro total;
};

consteval auto schema_of(std::type_identity<totals>)
{
    return refql::schema{refql::check{"nonnegative", refql::field<^^totals::base> >= euro{}},
        refql::index{"total_price", refql::schema_expr<[] {
            return refql::field<^^totals::base> + refql::field<^^totals::fee>;
        }>}};
}

void schema(auto& db)
{
    require(refql::create_table<totals>(db));
    auto report = require(refql::validate_table<totals>(db));
    for (auto& i : report.issues)
        std::cerr << int(i.kind) << ' ' << i.column << " expected " << i.expected << " got " << i.actual << '\n';
    CHECK(report.valid());
    require(db.execute("INSERT INTO totals(id, base) VALUES (1, 125)"));
    CHECK(require(refql::find<totals>(db, 1))->total == cents(175));
}

void arithmetic(auto& db)
{
    auto q = refql::select<invoice>().where(id == 1);
    auto amount = refql::multiply<2>(net, tax, rounding::half_even);
    auto [a,b,c,d,e,f,g,h] = require(refql::one(db, q.project(
        amount, net + amount, net * 2, refql::divide<4>(net, net),
        refql::rescale<2>(net * tax, rounding::half_away_from_zero),
        net - discount, refql::abs(-net), refql::divide<2>(net, -2, rounding::floor)))).value();
    CHECK(a == cents(12) && b == cents(137) && c == cents(250) && d == rate::from_raw(10000));
    CHECK(e == cents(13) && !f && g == cents(125) && h == cents(-63));
    CHECK(require(refql::execute(db, q.where(net + amount > cents(136)))).size() == 1);
    auto half = refql::multiply<2>(net, tax, rounding::half_away_from_zero);
    CHECK(require(refql::one(db, q.project(half))) == cents(13));
    constexpr auto source = refql::cte<invoice>;
    auto cte = refql::with(source.as(q), refql::select(source).project(source.column<^^invoice::net>() + cents(2)));
    CHECK(require(refql::execute(db, cte)).front() == cents(127));
    auto high = refql::money<EUR, 4>::from_raw(123);
    CHECK(require(refql::one(db, q.project(net + high)))->raw() == 12623);
    CHECK(require(refql::one(db, q.project(refql::divide<2>(discount, 0)))).value() == std::nullopt);
}

void dynamic(auto& db)
{
    auto q = refql::dynamic_select<invoice>();
    auto price = require(q.resolve("net"));
    auto ratio = require(q.resolve("tax"));
    auto other = require(q.resolve("foreign_amount"));
    CHECK(!price.add(other) && !price.multiply(other) && !price.add(ratio));
    CHECK(!price.divide(other, 2) && !price.multiply(ratio, 19) && !price.divide(2));
    CHECK(!price.add(cents(2)).value().as<dollar>());
    auto whole = require(require(price.rescale(0, rounding::ceil)).as<refql::money<EUR, 0>>());
    CHECK(require(refql::one(db, refql::select<invoice>().where(id == 1).project(whole)))->raw() == 2);
    CHECK(!price.as<dollar>() && !price.as<std::int64_t>() && !price.cast<double>());
    auto value = require(price.multiply(ratio, 2, rounding::half_even));
    CHECK(!value.as<dollar>() && !value.as<std::optional<euro>>());
    auto amount = require(value.as<euro>());
    auto half = require(require(price.divide(2, 2, rounding::half_even)).as<euro>());
    auto gross = require(require(price.add(value)).as<euro>());
    auto typed = require(q.resolve_as<euro>("net"));
    q.where(typed == cents(125));
    auto query = q.project(amount, half, gross, typed + cents(1));
    std::pmr::monotonic_buffer_resource arena;
    auto plan = require(refql::prepare_select(db, query));
    auto rows = require(plan.execute(query, refql::pmr::memory_resource{arena}));
    CHECK(rows.size() == 1 && (rows.front() == std::tuple{cents(12), cents(62), cents(137), cents(126)}));
    {
        auto cursor = require(plan.stream(query));
        CHECK(require(cursor.next()).value() == rows.front());
        CHECK(!require(cursor.next()));
    }
    int seen = 0;
    require(plan.for_each_view(query, [&](const auto& view) {
        ++seen;
        CHECK(refql::own(view) == rows.front());
        return true;
    }));
    CHECK(seen == 1);
    auto make = [](int divisor, rounding mode) {
        return refql::select<invoice>().where(id == 1).project(refql::divide<2>(net, divisor, mode));
    };
    auto prepared = require(refql::prepare_select(db, make(2, rounding::half_even)));
    CHECK(require(prepared.execute(make(5, rounding::half_even))).front() == cents(25));
    CHECK(!prepared.execute(make(2, rounding::ceil)));
}

void grouped(auto& db)
{
    auto q = refql::select<invoice>();
    auto average = refql::avg<2>(net, rounding::half_even);
    auto [total, avg, min, max, more, filtered] = require(refql::one(db, q.project(
        refql::sum(net), average, refql::min(net), refql::max(net),
        refql::avg<3>(net), refql::avg<2>(net).filter(id == 1)))).value();
    CHECK(total == cents(253) && avg == cents(126) && min == cents(125) && max == cents(128));
    CHECK(more->raw() == 1265 && filtered == cents(125));
    auto empty = require(refql::one(db, q.where(id < 0).project(average, refql::sum(net)))).value();
    CHECK(!std::get<0>(empty) && !std::get<1>(empty));
    auto w = refql::window().order_by(id.ascending());
    auto rows = require(refql::execute(db, q.order_by(id.ascending()).project(average.over(w))));
    CHECK(rows.size() == 2 && rows[0] == cents(125) && rows[1] == cents(126));
    auto dynamic = refql::dynamic_select<invoice>();
    auto price = require(dynamic.resolve_as<euro>("net"));
    auto agg = refql::avg<2>(price, rounding::half_away_from_zero);
    CHECK(require(refql::one(db, dynamic.project(agg))).value() == cents(127));
    auto groups = q.group_by(tax).having(refql::sum(net) > cents(200)).project(tax, average);
    CHECK(require(refql::execute(db, groups)).size() == 1);
}

// Differentially check the SQL renderer and binary codecs with signs,
// cancellation, ties and large intermediates. Keep a single ordered scan
// per mode so thousands of rows do not mean thousands of round trips.
void matrix(auto& db)
{
    require(db.execute("DELETE FROM invoice"));
    std::vector<invoice> input;
    std::mt19937_64 rng(32);
    for (int i = 0; i < 2048; ++i) {
        auto n = std::uniform_int_distribution<std::int64_t>(-1000000000000, 1000000000000)(rng);
        auto d = std::uniform_int_distribution<int>(-250000, 250000)(rng);
        if (i < 1000) { n = i - 500; d = i % 2 ? -5000 : 5000; }
        input.push_back({i, cents(n), rate::from_raw(d ? d : 1), {}, {}});
    }
    require(refql::insert_many(db, input, refql::without_keys));
    auto frame = refql::window().order_by(id.ascending()).rows_between(refql::preceding(1), refql::current_row);
    auto rolling = refql::select<invoice>().order_by(id.ascending()).project(
        refql::avg<2>(net, rounding::half_even).over(frame), refql::sum(net).over(frame));
    auto rows = require(refql::execute(db, rolling));
    CHECK(rows.size() == input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        auto [avg, sum] = rows[i];
        auto expected = i ? require(refql::add(input[i].net, input[i-1].net)) : input[i].net;
        CHECK(sum == expected);
        CHECK(avg == require(refql::divide<2>(expected, i ? 2 : 1, rounding::half_even)));
    }
    for (auto mode : {rounding::toward_zero, rounding::floor, rounding::ceil,
                      rounding::half_away_from_zero, rounding::half_even}) {
        auto q = refql::select<invoice>().order_by(id.ascending()).project(
            refql::multiply<2>(net, tax, mode), refql::divide<2>(net, tax, mode),
            refql::rescale<0>(net, mode), refql::divide<2>(net, 2, mode));
        auto results = require(refql::execute(db, q));
        CHECK(results.size() == input.size());
        for (std::size_t i = 0; i < input.size(); ++i) {
            auto [product, quotient, whole, half] = results[i];
            auto n = input[i].net;
            auto d = input[i].tax;
            CHECK(product == require(refql::multiply<2>(n, d, mode)));
            CHECK(quotient == require(refql::divide<2>(n, d, mode)));
            CHECK(whole == require(refql::rescale<0>(n, mode)));
            CHECK(half == require(refql::divide<2>(n, 2, mode)));
        }
    }
}

void failures(auto& db, auto& tx)
{
    auto fails = [&](auto work) {
        auto mark = require(tx.make_savepoint());
        CHECK(!work());
        require(mark.rollback());
        require(mark.commit());
    };
    auto q = refql::select<invoice>().where(id == 1);
    fails([&] { return refql::execute(db, q.project(net + cents(hi))); });
    fails([&] { return refql::execute(db, q.project(refql::divide<2>(net, 0))); });
    fails([&] { return refql::execute(db, q.project(refql::multiply<2>(net, tax))); });
    fails([&] { return refql::execute(db, q.project(refql::rescale<18>(net * 100))); });
    fails([&] { return refql::execute(db, refql::select<invoice>().project(refql::avg<2>(net))); });
    fails([&] { return db.execute("INSERT INTO totals(id,base) VALUES(2,-1)"); });
    fails([&] { return db.execute("INSERT INTO totals(id,base) VALUES(2,9223372036854775807)"); });
#ifdef DB_sqlite
    fails([&] {
        require(db.execute("UPDATE invoice SET net=1.5 WHERE id=1"));
        return refql::execute(db, q.project(net + cents(1)));
    });
#else
    // A numeric column with the same name must not let a final BIGINT
    // cast silently round a fractional coefficient to a valid amount.
    fails([&] {
        require(db.execute("ALTER TABLE invoice ALTER COLUMN net TYPE numeric USING net + 0.25"));
        auto dynamic = refql::dynamic_select<invoice>();
        auto price = require(dynamic.resolve_as<euro>("net"));
        return refql::execute(db, dynamic.project(refql::sum(price)));
    });
    fails([&] {
        require(db.execute("ALTER TABLE invoice ALTER COLUMN net TYPE numeric USING net + 0.25"));
        return refql::execute(db, q.project(refql::multiply<2>(net, tax, rounding::half_even)));
    });
#endif
    auto upsert = refql::upsert(invoice{1, cents(7), {}, {}, {}})
        .set(net, net + refql::excluded(net)).returning(net);
    CHECK(require(refql::execute(db, upsert)).front() == cents(132));
    require(db.execute("DELETE FROM invoice"));
    auto add = [&](int key, auto v) {
        require(refql::insert(db, invoice{key,cents(v),rate::from_raw(10000),{}, {}}));
    };
    add(1,hi);
    add(2,hi);
    auto all = refql::select<invoice>();
    CHECK(require(refql::one(db, all.project(refql::avg<2>(net)))).value() == cents(hi));
    fails([&] { return refql::execute(db, all.project(refql::sum(net))); });
    add(3,lo);
    CHECK(require(refql::one(db, all.project(refql::sum(net)))).value() == cents(hi-1));
    CHECK(require(refql::one(db, q.project(refql::multiply<2>(net, tax)))) == cents(hi));
    auto lowest = all.where(id == 3);
    fails([&] { return refql::execute(db, lowest.project(-net)); });
    fails([&] { return refql::execute(db, lowest.project(refql::divide<2>(net, -1))); });
    fails([&] { return refql::execute(db, refql::update<invoice>().set(net, net + cents(1)).all_rows()); });
    CHECK(require(refql::find<invoice>(db, 1))->net == cents(hi));
    CHECK(require(refql::one(db, lowest.project(refql::multiply<2>(net, tax)))) == cents(lo));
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
    schema(db);
    require(refql::create_table<invoice>(db));
    CHECK(require(refql::validate_table<invoice>(db)).valid());
    require(refql::insert(db, invoice{1,cents(125),rate::from_raw(1000),{}, {}}));
    require(refql::insert(db, invoice{2,cents(128),rate::from_raw(1000),cents(2), {}}));
    arithmetic(db);
    dynamic(db);
    grouped(db);
    failures(db, tx);
    matrix(db);
    require(tx.rollback());
}
