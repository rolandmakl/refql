#include "common/dataset.hpp"
#include "backend.hpp"

namespace bench {

struct refql_bench_event
{
    [[=refql::primary_key{}]] int id;
    int team;
};

struct ranked
{
    int id;
    std::int64_t position;
};

struct number { int n; };

void measure(db_type& db, std::string name, auto query, auto verify)
{
    for (bool reuse : {false, true}) {
        benchmark::RegisterBenchmark("analytics/" + name + (reuse ? "/reuse" : "/once"),
            [&db, query, verify, reuse](benchmark::State& state) {
                auto run = [&](auto read) {
                    auto rows = read();
                    verify(rows);
                    for (auto _ : state) {
                        auto result = read();
                        benchmark::DoNotOptimize(result);
                    }
                    state.SetItemsProcessed(state.iterations() * rows.size());
                };
                if (reuse) {
                    auto plan = take(refql::prepare_select(db, query));
                    run([&] { return take(plan.execute(query)); });
                } else {
                    run([&] { return take(refql::execute(db, query)); });
                }
            })->UseRealTime();
    }
}

void analytics(db_type& db)
{
    constexpr auto key = refql::field<^^refql_bench_event::id>;
    constexpr auto group = refql::field<^^refql_bench_event::team>;
    auto input = refql::select<refql_bench_event>().where(key <= 1000);
    auto check_ids = [](const auto& rows) {
        check(rows.size() == 1000);
        for (int i = 0; i < 1000; ++i)
            check(rows[i] == i + 1);
    };
    measure(db, "plain", input.order_by(key.ascending()).project(key), check_ids);
    constexpr auto filtered = refql::cte<refql_bench_event>;
    measure(db, "cte", refql::with(filtered.as(input),
        refql::select(filtered).order_by(key.ascending()).project(key)), check_ids);

    constexpr auto seq = refql::cte<number>;
    constexpr auto n = seq.column<^^number::n>();
    auto seed = refql::select<refql_bench_event>().where(key == 1).project<number>(refql::into<^^number::n>(key));
    auto step = refql::select(seq).where(n < 1000).project<number>(refql::into<^^number::n>(n + 1));
    measure(db, "recursive", refql::with(seq.recursive(seed, step),
        refql::select(seq).order_by(n.ascending()).project(n)), check_ids);

    auto spec = refql::window().partition_by(group).order_by(key.ascending());
    auto moving = spec.rows_between(refql::preceding(1), refql::current_row);
    measure(db, "rolling", input.order_by(key.ascending()).project(refql::sum(key).over(moving)),
        [](const auto& rows) {
            check(rows.size() == 1000);
            for (int i = 1; i <= 1000; ++i)
                check(rows[i - 1] == (i <= 10 ? i : 2 * i - 10));
        });

    auto top = [&](std::string mode, auto base, auto w) {
        constexpr auto scores = refql::cte<ranked>;
        auto ranked_rows = base.template project<ranked>(
            refql::into<^^ranked::id>(key), refql::into<^^ranked::position>(refql::row_number().over(w)));
        auto position = scores.column<^^ranked::position>();
        auto value = scores.column<^^ranked::id>();
        auto best = refql::select(scores).where(position <= 3).order_by(value.ascending()).project(value);
        measure(db, "top3/" + mode, refql::with(scores.as(ranked_rows), best),
            [](const auto& rows) {
                check(rows.size() == 30);
                for (int i = 0; i < 30; ++i)
                    check(rows[i] == i + 1);
            });
    };
    top("typed", input, spec);
    auto dynamic = input.dynamic();
    auto w = refql::dynamic_window(dynamic);
    w.partition_by(take(dynamic.resolve("team"))).order_by(take(dynamic.resolve("id")).ascending());
    top("dynamic", dynamic, w);
}

} // namespace bench

int main(int argc, char** argv) try
{
    using namespace bench;
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 1;
    database fixture("memory");
    auto& db = fixture.db;
    auto tx = take(db.begin_transaction());
    take(refql::create_table<refql_bench_event>(db));
    take(db.execute("WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<1000) "
                    "INSERT INTO refql_bench_event SELECT i, (i-1)%10 FROM seq"));
    analytics(db);
    check(benchmark::RunSpecifiedBenchmarks() > 0);
    benchmark::Shutdown();
    take(tx.rollback());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
