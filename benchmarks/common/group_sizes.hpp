#ifndef REFQL_BENCHMARK_GROUP_SIZES_H
#define REFQL_BENCHMARK_GROUP_SIZES_H

#include "comparisons.hpp"

namespace bench {

template<class T, bool Count = true>
void group_cases(db_type& db, std::string fixture, int n, bool reuse = false, std::string text = payload)
{
    auto add = [&](std::string width, auto... options) {
        auto name = "groups/" + fixture + "/" + width + "/" + std::to_string(n);
        benchmark::RegisterBenchmark(name, [&db, n, reuse, text, options...](benchmark::State& state) {
            bulk<T>(state, db, n, reuse, text, options...);
        })->UseRealTime()->Iterations(reuse ? 3 : 1);
    };
    if constexpr (Count)
        add("default", refql::without_keys);
    else
        add("default");
    auto sized = [&](std::string width, refql::batch_size size) {
        if constexpr (Count)
            add(width, refql::without_keys | size);
        else
            add(width, size);
    };
    sized("auto", {});
    for (std::size_t width : {64, 256, 512, 1024})
        if (width <= 512 || (Count && n > 1024))
            sized(std::to_string(width), refql::batch_size{width});
}

inline void group_sizes(db_type& db)
{
    for (int n : {513, 1000, 1025, 10000})
        group_cases<generated>(db, "generated", n);
    group_cases<given>(db, "supplied", 10000);
    group_cases<given, false>(db, "keys", 10000);
    group_cases<generated>(db, "reuse", 1000, true);
    group_cases<generated>(db, "large", 1000, false, std::string(4096, 'x'));
    group_cases<refql_bench_wide>(db, "wide", 4096);
}

} // namespace bench

#endif // REFQL_BENCHMARK_GROUP_SIZES_H
