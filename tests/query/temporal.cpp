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
using namespace std::chrono;
using test::require;
using precise = sys_time<microseconds>;
struct event
{
    [[=refql::primary_key{}]] int id;
    sys_seconds started;
    std::optional<sys_seconds> finished;
    seconds timeout;
    precise instant;
    sys_days day;
    refql::time_of_day clock;
    milliseconds delay;
};

constexpr auto id = refql::field<^^event::id>;
constexpr auto started = refql::field<^^event::started>;
constexpr auto finished = refql::field<^^event::finished>;
constexpr auto timeout = refql::field<^^event::timeout>;
constexpr auto instant = refql::field<^^event::instant>;
constexpr auto civil = refql::field<^^event::day>;
constexpr auto clock_field = refql::field<^^event::clock>;
constexpr auto delay = refql::field<^^event::delay>;

template<class L, class R>
concept plus = requires(L lhs, R rhs) { lhs + rhs; };
static_assert(!plus<decltype(started), decltype(started)>);
static_assert(!plus<decltype(started), months>);
static_assert(!plus<decltype(timeout), int>);
static_assert(std::same_as<decltype(started + 10ms)::value_type, sys_time<milliseconds>>);
static_assert(std::same_as<decltype(instant - started)::value_type, microseconds>);

struct archive
{
    [[=refql::primary_key{}]] int id;
    sys_seconds created;
    sys_seconds expires;
    [[=refql::generated_column{refql::date_of(refql::field<^^archive::created>)}]] sys_days created_on;
};
constexpr auto created = refql::field<^^archive::created>;
constexpr auto bucket = refql::schema_expr<[] { return refql::start_of_month(created); }>;
consteval auto schema_of(std::type_identity<archive>)
{
    return refql::schema{
        refql::check{"valid_period", refql::field<^^archive::expires> >= created},
        refql::index{"archive_month", bucket}
    };
}

void schema(auto& db)
{
    require(refql::create_table<archive>(db));
    auto report = require(refql::validate_table<archive>(db));
    for (auto& i : report.issues)
        std::cerr << int(i.kind) << ' ' << i.column << " expected " << i.expected << " got " << i.actual << '\n';
    CHECK(report.valid());
    require(refql::insert(db, archive{1, sys_seconds{-1s}, sys_seconds{}, {}}));
    auto date = refql::field<^^archive::created_on>;
    auto query = refql::select<archive>().where(bucket == sys_days{1969y/December/1}).project(date);
    CHECK(require(refql::one(db, query)).value() == sys_days{1969y/December/31});
}

void calendar(auto& db)
{
    auto q = refql::select<event>().where(id == 1);
    auto parts = q.project(refql::year(instant), refql::month(instant), refql::day(instant), refql::weekday(instant),
        refql::day_of_year(instant), refql::hour(instant), refql::minute(instant), refql::second(instant),
        refql::microsecond(instant), refql::hour(clock_field), refql::microsecond(clock_field));
    CHECK((require(refql::one(db, parts)).value() == std::tuple{1969,12,31,3,365,23,59,59,999999,12,123456}));
    auto dates = q.project(refql::date_of(instant), refql::time_of(instant), refql::start_of_week(instant),
        refql::start_of_month(instant), refql::start_of_quarter(instant), refql::start_of_year(instant));
    auto [date, time, week, month, quarter, year] = require(refql::one(db, dates)).value();
    CHECK(date == sys_days{1969y/December/31} && time.since_midnight == 24h - 1us);
    CHECK(week == sys_days{1969y/December/29} && month == sys_days{1969y/December/1});
    CHECK(quarter == sys_days{1969y/October/1} && year == sys_days{1969y/January/1});
    auto boundaries = q.project(refql::add_days(civil, 1), refql::add_months(civil, 1),
        refql::add_years(refql::add_months(civil, 1), 1), refql::add_months(started, -1), civil + days{2}, civil - civil);
    auto [tomorrow, leap, next, prior, two, zero] = require(refql::one(db, boundaries)).value();
    CHECK(tomorrow == sys_days{2024y/February/1} && leap == sys_days{2024y/February/29});
    CHECK(next == sys_days{2025y/February/28} && prior == sys_days{2024y/February/29} + 1h);
    CHECK(two == sys_days{2024y/February/2} && zero == days{0});
}

void arithmetic(auto& db)
{
    auto q = refql::select<event>().where(id == 1);
    auto times = q.project(refql::floor<days>(instant), refql::floor<hours>(instant),
        refql::floor<minutes>(instant), refql::floor<seconds>(instant), refql::floor<milliseconds>(instant),
        refql::time_point_cast<seconds>(instant), refql::time_point_cast<milliseconds>(instant));
    auto [d,h,m,s,ms,trunc,tms] = require(refql::one(db, times)).value();
    CHECK(d == sys_days{days{-1}} && h == sys_seconds{-1h} && m == sys_seconds{-1min});
    CHECK(s == sys_seconds{-1s} && ms == sys_time<milliseconds>{-1ms});
    CHECK(trunc == sys_seconds{} && tms == sys_time<milliseconds>{});
    auto spans = q.project(started + timeout, started + delay, 24h + started, finished - started,
        refql::duration_count<minutes>(finished - started), refql::duration_cast<milliseconds>(timeout),
        refql::abs(started - finished), timeout + delay, instant - 1us);
    auto [a,b,c,elapsed,n,converted,absolute,mixed,previous] = require(refql::one(db, spans)).value();
    auto start = sys_days{2024y/March/31} + 1h;
    CHECK(a == start + 75s && b == start + 1500ms && c == start + 24h);
    CHECK(elapsed == 125s && n == 2 && converted == 75000ms && absolute == 125s);
    CHECK(mixed == 76500ms && previous == precise{-2us});
    auto nulls = refql::select<event>().where(id == 2).project(refql::hour(finished), finished - started);
    auto [hour, duration] = require(refql::one(db, nulls)).value();
    CHECK(!hour && !duration);
    auto clocks = require(refql::one(db, q.project(refql::now(), refql::now()))).value();
    CHECK(std::get<0>(clocks) == std::get<1>(clocks));
}

void dynamic(auto& db)
{
    auto q = refql::dynamic_select<event>();
    auto start = require(q.resolve_as<sys_seconds>("started"));
    auto span = require(q.resolve_as<seconds>("timeout"));
    CHECK(!q.resolve_as<milliseconds>("timeout"));
    auto field = require(q.resolve("started"));
    CHECK(!field.add(field));
    auto end = require(field.add(require(q.resolve("timeout"))));
    CHECK(!end.template as<seconds>());
    auto expiry = require(end.template as<sys_seconds>());
    q.where(start + span < refql::now()).where(id == 1);
    auto selected = q.project(refql::year(start), expiry);
    std::pmr::monotonic_buffer_resource arena;
    auto plan = require(refql::prepare_select(db, selected));
    auto rows = require(plan.execute(selected, refql::pmr::memory_resource{arena}));
    CHECK(rows.size() == 1 && std::get<0>(rows.front()) == 2024);
    CHECK(std::get<1>(rows.front()) == sys_days{2024y/March/31} + 1h + 75s);
    {
        auto cursor = require(plan.stream(selected));
        CHECK(require(cursor.next()).value() == rows.front());
        CHECK(!require(cursor.next()));
    }
    int seen = 0;
    require(plan.for_each_view(selected, [&](const auto& view) {
        ++seen;
        CHECK(refql::own(view) == rows.front());
        return true;
    }));
    CHECK(seen == 1);

    auto make = [](seconds increment) {
        return refql::select<event>().where(id == 1).project(started + increment);
    };
    auto prepared = require(refql::prepare_select(db, make(1s)));
    CHECK(require(prepared.execute(make(2s))).front() == sys_days{2024y/March/31} + 1h + 2s);
    auto runtime = require(field.add(2s));
    auto output = require(runtime.template as<sys_seconds>());
    CHECK(require(refql::execute(db, q.project(output))).front() == sys_days{2024y/March/31} + 1h + 2s);
}

void grouped(auto& db)
{
    auto key = refql::start_of_month(started);
    auto groups = refql::select<event>().group_by(key).project(key, refql::sum(timeout),
        refql::avg(timeout), refql::min(civil), refql::max(instant), refql::sum(finished-started));
    auto [month, total, average, day, latest, elapsed] = require(refql::one(db, groups)).value();
    CHECK(month == sys_days{2024y/March/1} && total == 120s && average == 60);
    CHECK(day == sys_days{2024y/January/31} && latest == precise{1us} && elapsed == 125s);
    auto w = refql::window().order_by(id.ascending());
    auto rows = require(refql::execute(db, refql::select<event>().order_by(id.ascending())
        .project(refql::sum(timeout + 1s).over(w))));
    CHECK(rows.size() == 2 && rows[0] == 76s && rows[1] == 122s);
    auto change = refql::update<event>().set(timeout, timeout + 30s).where(id == 1).returning(timeout);
    CHECK(require(refql::execute(db, change)).front() == 105s);
}

void failures(auto& db, auto& tx)
{
    auto check_error = [&](auto work) {
        auto mark = require(tx.make_savepoint());
        CHECK(!work());
        require(mark.rollback());
        require(mark.commit());
    };
    auto query = refql::select<event>().where(id == 1);
    check_error([&] { return refql::execute(db, query.project(timeout + seconds::max())); });
    check_error([&] {
        return refql::execute(db, query.project(refql::duration_cast<microseconds>(timeout + seconds{10000000000000LL})));
    });
    check_error([&] {
        auto row = require(refql::find<event>(db, 1)).value();
        row.clock = refql::time_of_day{24h + 1us};
        return refql::update(db, row);
    });
    check_error([&] {
#ifdef DB_sqlite
        require(db.execute("UPDATE event SET started = 'broken' WHERE id = 1"));
#else
        require(db.execute("UPDATE event SET started = started + interval '1 microsecond' WHERE id = 1"));
#endif
        return refql::execute(db, query.project(refql::year(started)));
    });
    CHECK(require(refql::one(db, query.project(refql::year(started)))) == 2024);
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
#ifndef DB_sqlite
    require(db.execute("SET LOCAL TIME ZONE 'Europe/Budapest'"));
#endif
    require(refql::create_table<event>(db));
    CHECK(require(refql::validate_table<event>(db)).valid());
    auto start = sys_days{2024y/March/31} + 1h;
    require(refql::insert(db, event{1, start, start + 125s, 75s, precise{-1us},
        sys_days{2024y/January/31}, {12h + 123456us}, 1500ms}));
    require(refql::insert(db, event{2, start, {}, 45s, precise{1us},
        sys_days{2024y/March/1}, {24h}, 0ms}));
    CHECK(require(refql::find<event>(db, 2))->clock.since_midnight == 24h);
    schema(db);
    calendar(db);
    arithmetic(db);
    dynamic(db);
    grouped(db);
    failures(db, tx);
    require(tx.rollback());
}
