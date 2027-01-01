#include "common/dataset.hpp"
#include "backend.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <tuple>

namespace bench {
using namespace std::chrono;

struct m31_event
{
    [[=refql::primary_key{}]] int id;
    sys_seconds started;
    sys_seconds ended;
};

constexpr auto event_id = refql::field<^^m31_event::id>;
constexpr auto started = refql::field<^^m31_event::started>;
constexpr auto ended = refql::field<^^m31_event::ended>;

void seed(db_type& db)
{
    take(refql::create_table<m31_event>(db));
#ifdef DB_sqlite
    take(db.execute(R"(WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<100000)
        INSERT INTO m31_event SELECT i,i*10007-500000000,i*10007-500000000+i%1000 FROM seq)"));
#else
    take(db.execute("SET LOCAL TIME ZONE 'Europe/Budapest'"));
    take(db.execute(R"(INSERT INTO m31_event SELECT i, to_timestamp(i*10007-500000000),
        to_timestamp(i*10007-500000000+i%1000) FROM generate_series(1,100000) i)"));
#endif
    take(db.execute("ANALYZE m31_event"));
}

// Use the same native functions with explicit representation checks.
// Keep this reference independent of refql's SQL generation.
std::string checked_sql(std::string sql)
{
    auto checked = [](std::string name) {
#ifdef DB_sqlite
        // SQLite raises integer overflow in the invalid CASE arm.
        return "CASE WHEN typeof(" + name + ") = 'integer' THEN " + name
             + " ELSE abs(-9223372036854775808) END AS " + name;
#else
        return "CASE WHEN isfinite(" + name + ") AND date_bin(interval '1 second', " + name
             + ", timestamptz '2000-01-01 00:00:00+00') = " + name + " THEN " + name
             + " ELSE ('invalid instant ' || " + name + "::text)::timestamptz END AS " + name;
#endif
    };
    auto table = sql.find("m31_event");
    auto begin = sql.rfind(" FROM ", table) + 6;
    auto length = table + std::string_view("m31_event").size() - begin;
    sql.replace(begin, length, "(SELECT id, " + checked("started") + ", " + checked("ended") +
                               " FROM " + sql.substr(begin, length) + ") checked_events");
    return sql;
}

template<class Row>
void measure(db_type& db, std::ostream& csv, std::string_view name, std::string sql,
             auto typed, auto dynamic, auto decode, auto verify)
{
    driver_command validated(db, checked_sql(sql), true);
    driver_command native(db, std::move(sql), true);
    auto baseline = [&](driver_command& command) {
        std::vector<Row> rows;
        command.execute([](auto&) {}, [&](const auto& row) { rows.push_back(decode(row)); });
        return rows;
    };
    auto t = take(refql::prepare_select(db, typed));
    auto d = take(refql::prepare_select(db, dynamic));
    const auto expected = baseline(native);
    verify(expected);
    check(baseline(validated) == expected);
    check(take(t.execute(typed)) == expected && take(d.execute(dynamic)) == expected);

    constexpr int rounds = 12;
    constexpr std::string_view paths[]{"sql","checked_sql","typed","dynamic"};
    std::array<std::array<double, rounds>, 4> samples{};
    for (int round = 0; round < rounds; ++round) {
        for (int k = 0; k < 4; ++k) {
            int path = (k + round) % 4;
            auto begin = steady_clock::now();
            auto rows = path == 0 ? baseline(native) : path == 1 ? baseline(validated)
                      : path == 2 ? take(t.execute(typed)) : take(d.execute(dynamic));
            double ms = duration<double, std::milli>(steady_clock::now() - begin).count();
            check(rows == expected);
            csv << name << ',' << paths[path] << ',' << round << ',' << rows.size() << ',' << ms << '\n';
            samples[path][round] = ms;
        }
    }
    for (int i = 0; i < 4; ++i) {
        std::ranges::sort(samples[i]);
        std::cout << name << '/' << paths[i] << " median ms " << (samples[i][rounds/2-1] + samples[i][rounds/2]) / 2 << '\n';
    }
}

void project(db_type& db, std::ostream& csv)
{
    auto build = [](auto q, auto id, auto begin, auto end) {
        return q.order_by(id.ascending()).project(refql::date_of(begin), refql::year(begin),
                                                  refql::duration_count<seconds>(end - begin));
    };
    auto dynamic = refql::dynamic_select<m31_event>();
    auto begin = take(dynamic.resolve_as<sys_seconds>("started"));
    auto end = take(dynamic.resolve_as<sys_seconds>("ended"));
    using row = std::tuple<sys_days, int, std::int64_t>;
    measure<row>(db, csv, "projection",
#ifdef DB_sqlite
        "SELECT unixepoch(started,'unixepoch','start of day')/86400, "
        "CAST(strftime('%Y',started,'unixepoch') AS INTEGER), ended-started FROM m31_event ORDER BY id",
#else
        "SELECT (started AT TIME ZONE 'UTC')::date, EXTRACT(YEAR FROM started AT TIME ZONE 'UTC')::integer, "
        "EXTRACT(EPOCH FROM (ended-started))::bigint FROM public.m31_event ORDER BY id",
#endif
        build(refql::select<m31_event>(), event_id, started, ended), build(dynamic, event_id, begin, end),
        [](const auto& r) {
            return row{take(read_value<sys_days>(r,0)), take(read_value<int>(r,1)), take(read_value<std::int64_t>(r,2))};
        }, [](auto& rows) {
            check(rows.size() == 100000);
            int i = 0;
            for (auto& [date, year, length] : rows) {
                ++i;
                auto day = floor<days>(sys_seconds{seconds{i*10007-500000000}});
                check(date == day && year == int(year_month_day{day}.year()) && length == i%1000);
            }
        });
}

void grouped(db_type& db, std::ostream& csv)
{
    auto build = [](auto q, auto begin) {
        auto key = refql::start_of_month(begin);
        return q.group_by(key).order_by(key.ascending()).project(key, refql::count());
    };
    auto dynamic = refql::dynamic_select<m31_event>();
    auto begin = take(dynamic.resolve_as<sys_seconds>("started"));
    using row = std::tuple<sys_days, std::int64_t>;
    measure<row>(db, csv, "monthly",
#ifdef DB_sqlite
        "SELECT unixepoch(started,'unixepoch','start of month')/86400, count(*) FROM m31_event GROUP BY 1 ORDER BY 1",
#else
        "SELECT date_trunc('month',started AT TIME ZONE 'UTC')::date, count(*) FROM public.m31_event GROUP BY 1 ORDER BY 1",
#endif
        build(refql::select<m31_event>(), started), build(dynamic, begin),
        [](const auto& r) { return row{take(read_value<sys_days>(r,0)), take(read_value<std::int64_t>(r,1))}; },
        [](auto& rows) {
            std::int64_t n = 0;
            for (auto& [day, count] : rows) {
                check(year_month_day{day}.day() == std::chrono::day{1});
                n += count;
            }
            check(n == 100000);
        });
}
} // namespace bench

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ofstream csv(argv[1]);
    bench::check(csv.good());
    csv << "workload,path,round,rows,ms\n";
    bench::database storage("memory");
    auto& db = storage.db;
    auto tx = bench::take(db.begin_transaction());
    bench::seed(db);
    bench::project(db, csv);
    bench::grouped(db, csv);
    bench::take(tx.rollback());
}
