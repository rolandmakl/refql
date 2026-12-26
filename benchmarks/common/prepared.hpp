#ifndef REFQL_BENCHMARK_PREPARED_H
#define REFQL_BENCHMARK_PREPARED_H

#include "comparisons.hpp"

namespace bench {

inline auto page(int last, int team_id, int size)
{
    return refql::select<entry>().where(id > last && team == team_id).order_by(id.ascending()).limit(size);
}

// Both paths rebuild the same query with changing values. The prepared path
// keeps only initial preparation and final teardown outside the timed loop.
inline void prepared_queries(db_type& db)
{
    auto measure = [&](std::string mode, auto build, auto run, int size) {
        for (bool reuse : {false, true}) {
            auto name = "select/" + mode + (reuse ? "/reuse/" : "/once/") + std::to_string(size);
            benchmark::RegisterBenchmark(name, [&db, build, run, size, reuse](benchmark::State& state) {
                auto operation = prepare_if(reuse, [&] { return refql::prepare_select(db, build(0, 1, size)); });
                auto read = [&](int i, bool verify) {
                    const int last = i * 10;
                    const int team_id = i % 10 + 1;
                    auto query = build(last, team_id, size);
                    run(db, operation, query, [&](auto&& rows) {
                        if (verify) {
                            check(int(rows.size()) == size);
                            int j = 0;
                            for (const auto& row : rows) {
                                const int key = last + team_id + 10 * j++;
                                if constexpr (std::same_as<std::remove_cvref_t<decltype(row)>, entry>)
                                    check(row == entry{key, team_id, payload});
                                else
                                    check(std::get<0>(row.values()[0]) == key && std::get<2>(row.values()[1]) == payload);
                            }
                        }
                        benchmark::DoNotOptimize(rows);
                    });
                };
                read(0, true);
                read(37, true);
                int i = 0;
                for (auto _ : state) {
                    i = (i + 337) % 4000;
                    read(i, false);
                }
                state.SetItemsProcessed(state.iterations() * size);
            })->UseRealTime();
        }
    };
    auto eager = [](auto& db, auto& op, const auto& query, auto consume) {
        consume(take(op ? op->execute(query) : refql::execute(db, query)));
    };
    for (int n : {1, 20, 1000}) {
        measure("typed", page, eager, n);
        measure("dynamic", [](int last, int t, int size) { return page(last, t, size).dynamic(); }, eager, n);
    }
    auto project = [](int last, int t, int size) {
        auto q = page(last, t, size);
        return take(q.project(take(q.resolve("id")), take(q.resolve("label"))));
    };
    measure("batch", project, [](auto& db, auto& op, const auto& query, auto consume) {
        consume(take(op ? op->execute_batch(query) : refql::execute_batch(db, query)));
    }, 20);
    for (bool reuse : {false, true}) {
        auto name = reuse ? "select/stream/reuse/20" : "select/stream/once/20";
        benchmark::RegisterBenchmark(name, [&db, reuse](benchmark::State& state) {
            auto operation = prepare_if(reuse, [&] { return refql::prepare_select(db, page(0, 1, 20)); });
            auto read = [&](int i, bool verify) {
                const int last = i * 10;
                const int team_id = i % 10 + 1;
                auto query = page(last, team_id, 20);
                auto drain = [&](auto rows) {
                    int j = 0;
                    while (auto row = take(rows.next())) {
                        if (verify)
                            check(*row == entry{last + team_id + j * 10, team_id, payload});
                        ++j;
                    }
                    check(j == 20);
                };
                if (operation)
                    drain(take(operation->stream(query)));
                else
                    drain(take(refql::stream(db, query)));
            };
            read(0, true);
            read(37, true);
            int i = 0;
            for (auto _ : state) {
                i = (i + 337) % 4000;
                read(i, false);
            }
            state.SetItemsProcessed(state.iterations() * 20);
        })->UseRealTime();
    }
    benchmark::RegisterBenchmark("select/prepare_close", [&db](benchmark::State& state) {
        auto query = page(0, 1, 20);
        for (auto _ : state) {
            auto operation = take(refql::prepare_select(db, query));
            benchmark::DoNotOptimize(operation);
        }
    })->UseRealTime();
}

} // namespace bench

#endif // REFQL_BENCHMARK_PREPARED_H
