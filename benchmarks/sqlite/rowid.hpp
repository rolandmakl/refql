#ifndef REFQL_SQLITE_BENCHMARK_ROWID_H
#define REFQL_SQLITE_BENCHMARK_ROWID_H

#include "../common/generated_inserts.hpp"
#include "../../src/sqlite/rowid.hpp"

namespace bench {

inline void rowid_inserts(db_type& db)
{
    constexpr auto policy = refql::sqlite::rowid_keys{};
    for (int n : {1, 10, 100, 1000, 10000}) {
        auto add = [&](std::string mode, auto run) {
            auto name = "rowid/" + mode + "/" + std::to_string(n);
            benchmark::RegisterBenchmark(name, [&db, n, run](benchmark::State& state) {
                run(state, db, n);
            })->UseRealTime();
        };
        add("returning/once", [](auto& state, auto& db, int n) {
            measure_inserts(state, db, n, [&](const auto& data) { return take(refql::insert_many(db, data)); });
        });
        add("rowid_keys/once", [policy](auto& state, auto& db, int n) {
            measure_inserts(state, db, n, [&](const auto& data) { return take(refql::insert_many(db, data, policy)); });
        });
        auto prepared = [&](std::string mode, auto... options) {
            add(mode, [options...](auto& state, auto& db, int n) {
                auto plan = take(refql::prepare_insert_many<generated>(db, n, options...));
                measure_inserts(state, db, n, [&](const auto& data) { return take(plan.execute(data)); });
            });
        };
        prepared("returning/reuse");
        prepared("rowid_keys/reuse", policy);
    }

    benchmark::RegisterBenchmark("rowid/prepare_close", [&db, policy](benchmark::State& state) {
        for (auto _ : state) {
            auto plan = take(refql::prepare_insert_many<generated>(db, 1, policy));
            benchmark::DoNotOptimize(plan);
        }
    })->UseRealTime();
    benchmark::RegisterBenchmark("rowid/verify", [&db](benchmark::State& state) {
        auto tx = take(db.begin_transaction());
        auto check_key = take(refql::sqlite::detail::prepare_rowid_check(db, "refql_bench_generated"));
        for (auto _ : state)
            take(refql::sqlite::detail::verify_rowid_key(check_key, "id"));
        take(tx.commit());
    })->UseRealTime();
}

} // namespace bench

#endif // REFQL_SQLITE_BENCHMARK_ROWID_H
