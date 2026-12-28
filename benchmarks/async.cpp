#include <benchmark/benchmark.h>
#include <refql/async.hpp>

#include <latch>
#include "driver_query.hpp"

namespace {
namespace ra = refql::async;
using pool = ra::pool<driver::connection>;

ra::task<int> awaited(pool& workers)
{
    co_return co_await workers.schedule(query);
}

template<class Fn>
void measure(const char* name, Fn fn, int width = 1)
{
    benchmark::RegisterBenchmark(name, [fn, width](benchmark::State& state) {
        for (auto _ : state) {
            auto value = fn();
            benchmark::DoNotOptimize(value);
            if (value != width)
                throw std::runtime_error("incorrect query result");
        }
        state.SetItemsProcessed(state.iterations() * width);
    })->UseRealTime();
}

constexpr int width = 32;

int batch(pool& workers)
{
    ra::operation<int> pending[width];
    for (auto& op : pending)
        op = workers.schedule(query);
    int sum = 0;
    for (auto& op : pending)
        sum += take(op.get());
    return sum;
}

void cancellation(benchmark::State& state, pool& workers)
{
    std::latch started{1}, release{1};
    auto blocker = workers.schedule([&](driver::connection&) {
        started.count_down();
        release.wait();
    });
    started.wait();
    for (auto _ : state) {
        auto pending = workers.schedule(query);
        if (!pending.cancel() || ra::error_of(pending.get().error()) != ra::errc::cancelled)
            state.SkipWithError("job was not cancelled");
    }
    release.count_down();
    take(blocker.get());
    state.SetItemsProcessed(state.iterations());
}
} // namespace

int main(int argc, char** argv)
try {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 2;
#ifdef DB_sqlite
    test::temporary_directory dir;
    driver::connection_factory factory{dir.file("async.db")};
#else
    const auto* info = std::getenv("REFQL_BENCH_POSTGRES");
    if (!info || !*info)
        throw std::runtime_error("set REFQL_BENCH_POSTGRES");
    driver::connection_factory factory{info};
#endif
    auto db = take(factory());
    auto one = take(ra::make_pool(factory, {.capacity = width}));
    auto four = take(ra::make_pool(factory, {.workers = 4, .capacity = width}));
    measure("async/direct", [&] { return take(query(db)); });
    measure("async/future", [&] { return take(one.submit(query).get()); });
    measure("async/operation", [&] { return take(one.schedule(query).get()); });
    measure("async/callback", [&] {
        int value = 0;
        auto done = one.schedule(query).then([&](auto result) { value = take(std::move(result)); });
        take(done.get());
        return value;
    });
    auto pinned = take(ra::make_pool(factory));
    auto prepared = take(ra::prepare(pinned, [](driver::connection& db) { return db.prepare("SELECT 1"); }).get());
    measure("async/prepared", [&] {
        return take(prepared.schedule([](auto& stmt) {
#ifdef DB_sqlite
            auto row = take(stmt.step());
            if (!row)
                throw std::runtime_error("missing SQLite row");
            int value = take(driver::read_value<int>(*row, 0));
            take(stmt.reset());
            return value;
#else
            auto rows = take(stmt.execute());
            return take(driver::read_value<int>(take(rows.row(0)), 0));
#endif
        }).get());
    });
    measure("async/coroutine", [&] { return take(awaited(one).get()); });
    measure("async/batch_one", [&] { return batch(one); }, width);
    measure("async/batch_four", [&] { return batch(four); }, width);
    measure("async/open_query_join", [&] {
        auto fresh = take(ra::make_pool(factory));
        return take(fresh.schedule(query).get());
    });
    benchmark::RegisterBenchmark("async/cancel_queued", [&](benchmark::State& state) {
        cancellation(state, one);
    })->UseRealTime();
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
