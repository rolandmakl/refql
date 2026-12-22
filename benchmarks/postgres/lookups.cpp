#include "sweep.hpp"

#include <random>

namespace bench {

void measure_lookup(benchmark::State& state, db_type& db, int rows, int count,
                    std::string_view distribution, bool reuse, auto options)
{
    std::mt19937 engine(17023);
    std::uniform_int_distribution<int> random_key(1, rows);
    std::vector<int> keys;
    std::vector<std::optional<entry>> expected;
    keys.reserve(count);
    expected.reserve(count);
    for (int i = 0; i < count; ++i) {
        int key = i + 1;
        if (distribution == "miss")
            key += rows;
        else if (distribution == "mixed") {
            if (i % 11 == 0)
                key = -1;
            else if (i % 17 == 0)
                key = keys.back();
            else
                key = random_key(engine);
        }
        keys.push_back(key);
        if (key < 1 || key > rows)
            expected.emplace_back();
        else
            expected.emplace_back(entry{key, (key - 1) % 10 + 1, payload});
    }

    auto measure = [&](auto read) {
        check(read() == expected);
        for (auto _ : state) {
            auto result = read();
            benchmark::DoNotOptimize(result);
        }
        state.SetItemsProcessed(state.iterations() * count);
    };
    if (reuse) {
        auto plan = take(refql::prepare_find_many<entry>(db, keys.size(), options));
        measure([&] { return take(plan.execute(keys)); });
    } else {
        measure([&] { return take(refql::find_many<entry>(db, keys, options)); });
    }
}

void register_lookups(db_type& db, int rows, int count, std::string distribution)
{
    for (bool reuse : {false, true}) {
        for (bool lateral : {false, true}) {
            for (auto width : widths) {
                auto name = std::string("lookup/") + (reuse ? "reuse/" : "once/")
                    + (lateral ? "lateral/" : "join/") + distribution + "/"
                    + std::to_string(count) + "/" + std::to_string(width);
                benchmark::RegisterBenchmark(name, [=, &db](benchmark::State& state) {
                    auto size = refql::batch_size{width};
                    if (lateral)
                        measure_lookup(state, db, rows, count, distribution, reuse,
                                       refql::postgres::lateral_lookup{} | size);
                    else
                        measure_lookup(state, db, rows, count, distribution, reuse, size);
                })->Iterations(10)->UseRealTime();
            }
        }
    }
}

} // namespace bench

int main(int argc, char** argv) try
{
    using namespace bench;
    int rows = table_size(argc, argv);
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 1;
    benchmark::AddCustomContext("rows", std::to_string(rows));
    database fixture("server");
    auto& db = fixture.db;
    auto tx = take(db.begin_transaction());
    take(refql::create_table<refql_bench_team>(db));
    take(refql::create_table<entry>(db));
    take(db.execute("INSERT INTO public.refql_bench_team SELECT generate_series(1,10)"));
    take(db.execute("INSERT INTO public.refql_bench_entry SELECT i,(i-1)%10+1,'" + payload
                    + "' FROM generate_series(1," + std::to_string(rows) + ") i"));
    take(db.execute("ANALYZE public.refql_bench_entry"));
    for (auto width : widths) {
        auto size = refql::batch_size{width};
        record_plan(db, width, "join", take(refql::prepare_find_many<entry>(db, width, size)));
        record_plan(db, width, "lateral",
                    take(refql::prepare_find_many<entry>(db, width, refql::postgres::lateral_lookup{} | size)));
    }
    for (auto distribution : {"mixed", "local", "miss"})
        register_lookups(db, rows, 512, distribution);
    register_lookups(db, rows, 2048, "mixed");
    check(benchmark::RunSpecifiedBenchmarks() > 0);
    benchmark::Shutdown();
    take(tx.rollback());
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
