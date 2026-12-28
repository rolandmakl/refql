#include <benchmark/benchmark.h>
#include <refql/connection_pool.hpp>

#include "driver_query.hpp"

namespace {

template<class Fn>
void measure(const char* name, Fn fn, int workers = 1)
{
    auto* test = benchmark::RegisterBenchmark(name, [fn](benchmark::State& state) {
        for (auto _ : state) {
            auto value = fn();
            benchmark::DoNotOptimize(value);
            if (value != 1)
                throw std::runtime_error("incorrect query result");
        }
        state.SetItemsProcessed(state.iterations());
    });
    test->UseRealTime();
    if (workers > 1)
        test->Threads(workers);
}

} // namespace

int main(int argc, char** argv)
try {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 2;
#ifdef DB_sqlite
    test::temporary_directory dir;
    driver::connection_factory factory{dir.file("pool.db")};
#else
    const auto* info = std::getenv("REFQL_BENCH_POSTGRES");
    if (!info || !*info)
        throw std::runtime_error("set REFQL_BENCH_POSTGRES");
    driver::connection_factory factory{info};
#endif
    auto db = take(factory());
#ifdef DB_sqlite
    take(db.execute("CREATE TABLE fixture(id INTEGER PRIMARY KEY)"));
#endif
    auto pool = take(refql::make_pool(factory, {.min_size = 1}));
    auto probe = take(refql::make_pool(factory, {.min_size = 1,
        .validation = refql::pool_validation_policy::probe}));
    auto reset = take(refql::make_pool(factory, {.min_size = 1,
        .reset = refql::pool_reset_policy::backend, .validation = refql::pool_validation_policy::probe}));
    measure("pool/lease", [&] {
        auto lease = take(pool.acquire());
        return int(bool(lease));
    });
    measure("pool/open_query_close", [&] {
        auto opened = take(factory.open());
        return take(query(opened));
    });
    measure("pool/direct_query", [&] { return take(query(db)); });
    measure("pool/scoped_query", [&] { return take(refql::with_connection(pool, query)); });
    measure("pool/probe_query", [&] { return take(refql::with_connection(probe, query)); });
    measure("pool/reset_probe_query", [&] { return take(refql::with_connection(reset, query)); });
    measure("pool/direct_transaction", [&] {
        auto tx = take(db.begin_transaction());
        int value = take(query(db));
        take(tx.commit());
        return value;
    });
    measure("pool/scoped_transaction", [&] { return take(refql::with_transaction(pool, query)); });
#ifdef DB_postgres
    auto shared = take(refql::make_pool(factory, {.min_size = 2, .max_size = 2}));
    measure("pool/two_sessions", [&] { return take(refql::with_connection(shared, query)); }, 4);
#endif
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
