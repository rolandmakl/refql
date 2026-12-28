#include <benchmark/benchmark.h>
#include <refql/async/mapping.hpp>

#include "driver_query.hpp"

namespace {
namespace ra = refql::async;
struct [[=refql::table{"refql_async_scan"}]] item
{
    [[=refql::primary_key{}]] int id;
};

int scan(auto& db, const auto& query)
{
    auto rows = take(refql::stream(db, query));
    int sum = 0;
    while (auto row = take(rows.next()))
        sum += row->id;
    return sum;
}

void measure(const char* name, auto run)
{
    benchmark::RegisterBenchmark(name, [run](benchmark::State& state) {
        for (auto _ : state) {
            int sum = run();
            benchmark::DoNotOptimize(sum);
            if (sum != 1024 * 1025 / 2)
                throw std::runtime_error("wrong scan checksum");
        }
        state.SetItemsProcessed(state.iterations() * 1024);
    })->UseRealTime();
}
} // namespace

int main(int argc, char** argv)
try {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 2;
#ifdef DB_sqlite
    test::temporary_directory dir;
    driver::connection_factory factory{dir.file("stream.db")};
#else
    const auto* info = std::getenv("REFQL_BENCH_POSTGRES");
    if (!info || !*info)
        throw std::runtime_error("set REFQL_BENCH_POSTGRES");
    driver::connection_factory factory{info};
#endif
    auto db = take(factory());
    take(refql::create_table<item>(db));
    take(db.execute("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<1024) "
                    "INSERT INTO refql_async_scan SELECT i FROM n"));
    auto workers = take(ra::make_pool(factory));
    auto query = refql::select<item>();
    measure("stream/direct", [&] { return scan(db, query); });
    measure("stream/worker_scan", [&] {
        return take(workers.schedule([&](auto& worker) { return scan(worker, query); }).get());
    });
    auto receive = [](auto rows) {
        int sum = 0;
        while (auto row = take(rows.next().get()))
            sum += row->id;
        return sum;
    };
    measure("stream/capacity_1", [&] { return receive(ra::stream(workers, query, {.capacity = 1})); });
    measure("stream/capacity_32", [&] { return receive(ra::stream(workers, query)); });
    auto pinned = take(ra::make_pool(factory));
    auto plan = take(ra::prepare_select(pinned, query).get());
    measure("stream/prepared_32", [&] { return receive(ra::stream(plan, query)); });
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
