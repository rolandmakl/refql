#include "../common/dataset.hpp"
#include "backend.hpp"

#include <chrono>

namespace bench {

struct refql_bench_stream
{
    [[=refql::primary_key{}]] int id;
    std::optional<std::string> label;
    std::vector<std::byte> content;
};

void scan(benchmark::State& state, db_type& db, int count, int bytes,
          bool prepared, bool borrowed, const auto&... options)
{
    using clock = std::chrono::steady_clock;
    const auto query = refql::select<refql_bench_stream>();
    auto plan = take(refql::prepare_select(db, query));
    auto once = [&] {
        int seen = 0;
        std::int64_t sum = 0;
        auto start = clock::now();
        auto first = start;
        auto read = [&](const auto& row) {
            if (++seen == 1)
                first = clock::now();
            sum += row.id + row.content.size() + (row.label ? row.label->size() : 0);
        };
        if (borrowed) {
            if (prepared)
                take(plan.for_each_view(query, read, options...));
            else
                take(refql::for_each_view(db, query, read, options...));
        } else {
            auto rows = take(prepared ? plan.stream(query, options...) : refql::stream(db, query, options...));
            while (auto row = take(rows.next()))
                read(*row);
        }
        check(seen == count && sum == std::int64_t(count) * (count + 1) / 2
            + std::int64_t(count) * bytes + std::int64_t(count - count / 3) * 48);
        return std::chrono::duration<double, std::micro>(first - start).count();
    };
    once();
    double first_us = 0;
    for (auto _ : state)
        first_us += once();
    state.counters["first_us"] = first_us / state.iterations();
    state.SetItemsProcessed(state.iterations() * count);
}

void register_scans(db_type& db, int count, int bytes)
{
    for (bool prepared : {false, true}) {
        for (bool borrowed : {false, true}) {
            auto add = [&](std::string setting, auto... options) {
                auto name = std::string("stream/") + (prepared ? "prepared/" : "once/")
                    + (borrowed ? "view/" : "own/") + setting;
                benchmark::RegisterBenchmark(name, [=, &db](benchmark::State& state) {
                    scan(state, db, count, bytes, prepared, borrowed, options...);
                })->Iterations(3)->MeasureProcessCPUTime()->UseRealTime();
            };
            add("1");
            for (std::size_t width : {16, 64, 256, 1024})
                add(std::to_string(width), refql::postgres::chunked{width});
            for (int us : {1, 4, 12, 20}) {
                auto wait = refql::postgres::active_wait{std::chrono::microseconds{us}};
                add("64-wait" + std::to_string(us) + "us", refql::postgres::chunked{64} | wait);
            }
        }
    }
}

} // namespace bench

int main(int argc, char** argv) try
{
    using namespace bench;
    std::string_view shape = argc > 1 ? argv[1] : "";
    if (shape != "small" && shape != "blob")
        throw std::runtime_error("expected small or blob");
    const int count = shape == "small" ? 100000 : 256;
    const int bytes = shape == "small" ? 32 : 65536;
    argv[1] = argv[0];
    ++argv;
    --argc;
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 1;
    benchmark::AddCustomContext("rows", std::to_string(count));
    benchmark::AddCustomContext("blob_bytes", std::to_string(bytes));
    database fixture("server");
    auto& db = fixture.db;
    auto tx = take(db.begin_transaction());
    take(refql::create_table<refql_bench_stream>(db));
    // Generate the fixture server-side so client peak RSS excludes an input
    // vector. Disable TOAST compression for the repeated binary payload.
    take(db.execute("ALTER TABLE public.refql_bench_stream ALTER COLUMN content SET STORAGE EXTERNAL"));
    take(db.execute("INSERT INTO public.refql_bench_stream SELECT i, CASE WHEN i%3<>0 THEN repeat('x',48) END,"
                    " repeat('a'," + std::to_string(bytes) + ")::bytea FROM generate_series(1,"
                    + std::to_string(count) + ") i"));
    take(db.execute("ANALYZE public.refql_bench_stream"));
    register_scans(db, count, bytes);
    check(benchmark::RunSpecifiedBenchmarks() > 0);
    benchmark::Shutdown();
    take(tx.rollback());
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
