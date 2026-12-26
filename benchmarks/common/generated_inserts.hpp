#ifndef REFQL_BENCHMARK_GENERATED_INSERTS_H
#define REFQL_BENCHMARK_GENERATED_INSERTS_H

#include "comparisons.hpp"

#include <unordered_map>

namespace bench {

inline void measure_inserts(benchmark::State& state, db_type& db, int n, auto insert, bool count_only = false)
{
    std::vector<generated> data;
    data.reserve(n);
    for (int i = 0; i < n; ++i)
        data.push_back({-1, payload + std::to_string(i)});

    for (auto _ : state) {
        auto tx = take(db.begin_transaction());
        auto keys = insert(data);
        take(tx.commit());
        state.PauseTiming();
        {
            auto rows = take(refql::list<generated>(db));
            check(rows.size() == data.size());
            check(keys.size() == (count_only ? 0 : data.size()));
            std::unordered_map<std::string, std::int64_t> by_label;
            for (auto& row : rows)
                check(by_label.emplace(std::move(row.label), row.id).second);
            for (std::size_t i = 0; i < data.size(); ++i) {
                auto id = by_label.at(data[i].label);
                check(data[i].id == -1 && (keys.empty() || id == keys[i]));
            }
            take(db.execute("DELETE FROM " + table("generated")));
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * n);
}

} // namespace bench

#endif // REFQL_BENCHMARK_GENERATED_INSERTS_H
