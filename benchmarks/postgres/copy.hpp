#ifndef REFQL_POSTGRES_BENCHMARK_COPY_H
#define REFQL_POSTGRES_BENCHMARK_COPY_H

#include "../common/comparisons.hpp"

namespace bench {

template<class T>
void copy_cases(db_type& db, std::string fixture, int n, std::string text = payload)
{
    auto add = [&](std::string mode, bool reuse, auto options) {
        auto name = "copy/" + fixture + "/" + mode + "/" + std::to_string(n);
        benchmark::RegisterBenchmark(name, [&db, n, reuse, text, options](benchmark::State& state) {
            bulk<T>(state, db, n, reuse, text, options);
        })->UseRealTime()->Iterations(n < 1000 || reuse ? 3 : 1);
    };
    constexpr auto grouped = refql::without_keys | refql::batch_size{};
    constexpr auto copy = refql::without_keys | refql::postgres::binary_copy{};
    add("grouped", false, grouped);
    add("binary", false, copy);
    add("grouped_reuse", true, grouped);
    add("binary_reuse", true, copy);
}

inline void copies(db_type& db)
{
    for (int n : {100, 1000, 10000})
        copy_cases<generated>(db, "generated", n);
    copy_cases<given>(db, "supplied", 10000);
    copy_cases<generated>(db, "large", 1000, std::string(4096, 'x'));
    copy_cases<refql_bench_wide>(db, "wide", 4096);
}

} // namespace bench

#endif // REFQL_POSTGRES_BENCHMARK_COPY_H
