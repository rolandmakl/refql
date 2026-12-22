#include "sweep.hpp"

#include <algorithm>
#include <chrono>
#include <numeric>
#include <random>

namespace bench {

struct changes
{
    std::vector<int> keys;
    std::vector<given> edits;
    std::int64_t matches = 0;

    explicit changes(int rows)
    {
        keys.resize(rows);
        std::iota(keys.begin(), keys.end(), 1);
        std::mt19937 engine(127);
        std::shuffle(keys.begin(), keys.end(), engine);
        keys.resize(512);
        edits.reserve(keys.size());
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i % 10 == 0)
                keys[i] = -keys[i];
            else
                ++matches;
            edits.push_back({payload + std::to_string(keys[i]), keys[i]});
        }
    }
};

void measure(benchmark::State& state, db_type& db, const changes& input, auto execute)
{
    using clock = std::chrono::steady_clock;
    auto run = [&] {
        auto tx = take(db.begin_transaction());
        const auto start = clock::now();
        const auto count = take(execute());
        const auto elapsed = std::chrono::duration<double>(clock::now() - start);
        check(count == input.matches);
        take(tx.rollback());
        return elapsed.count();
    };
    // Exercise automatic generic/custom plan selection before timing reuse.
    for (int i = 0; i < 6; ++i)
        run();
    for (auto _ : state)
        state.SetIterationTime(run());
    state.SetItemsProcessed(state.iterations() * input.keys.size());
    take(db.execute("VACUUM public.refql_bench_write"));
}

void register_changes(db_type& db, const changes& input, std::size_t width)
{
    auto size = refql::batch_size{width};
    auto filtered = refql::postgres::key_prefilter{} | size;
    record_plan(db, width, "update", take(refql::prepare_update_many<given>(db, width, size)));
    record_plan(db, width, "prefilter", take(refql::prepare_update_many<given>(db, width, filtered)));
    record_plan(db, width, "erase", take(refql::prepare_erase_many<given>(db, width, size)));

    for (bool reuse : {false, true}) {
        auto add = [&](std::string strategy, auto run) {
            auto name = strategy + (reuse ? "/reuse/" : "/once/") + std::to_string(width);
            benchmark::RegisterBenchmark(name, run)->Iterations(5)->UseManualTime();
        };
        auto update = [&](std::string strategy, auto options) {
            add(strategy, [&, reuse, options](benchmark::State& state) {
                if (reuse) {
                    auto plan = take(refql::prepare_update_many<given>(db, input.edits.size(), options));
                    measure(state, db, input, [&] { return plan.execute(input.edits); });
                } else {
                    measure(state, db, input, [&] { return refql::update_many(db, input.edits, options); });
                }
            });
        };
        update("update", size);
        update("prefilter", filtered);
        add("erase", [&, reuse, size](benchmark::State& state) {
            if (reuse) {
                auto plan = take(refql::prepare_erase_many<given>(db, input.keys.size(), size));
                measure(state, db, input, [&] { return plan.execute(input.keys); });
            } else {
                measure(state, db, input, [&] { return refql::erase_many<given>(db, input.keys, size); });
            }
        });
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
    take(refql::create_table<given>(db));
    take(db.execute("ALTER TABLE public.refql_bench_write SET (autovacuum_enabled=false)"));
    take(db.execute("INSERT INTO public.refql_bench_write SELECT 'old', i FROM generate_series(1,"
                    + std::to_string(rows) + ") i"));
    take(db.execute("VACUUM ANALYZE public.refql_bench_write"));
    changes input(rows);
    for (auto width : widths)
        register_changes(db, input, width);
    check(benchmark::RunSpecifiedBenchmarks() > 0);
    benchmark::Shutdown();
    take(db.execute("DROP TABLE public.refql_bench_write"));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
