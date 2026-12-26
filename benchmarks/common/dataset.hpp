#ifndef REFQL_BENCHMARK_DATASET_H
#define REFQL_BENCHMARK_DATASET_H

#include <benchmark/benchmark.h>
#include <refql/crud.hpp>
#include <refql/query.hpp>

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace bench {

template<class T>
T take(refql::result<T> result)
{
    if (!result)
        throw std::runtime_error(result.error().operation + " " + result.error().message);
    return std::move(result).value();
}

inline void check(bool valid)
{
    if (!valid)
        throw std::runtime_error("benchmark result differs from the fixture");
}

struct refql_bench_team
{
    [[=refql::primary_key{}]] int id;
};

struct refql_bench_entry
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^refql_bench_team::id}]] int team;
    std::string label;
    bool operator==(const refql_bench_entry&) const = default;
};

using entry = refql_bench_entry;

struct wide
{
    int id;
    int team;
    std::string label, a, b, c, d, e, f, g;
};

struct refql_bench_write
{
    std::string label;
    [[=refql::primary_key{}]] int id;
};

struct refql_bench_generated
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
};

using given = refql_bench_write;
using generated = refql_bench_generated;
constexpr auto id = refql::field<^^entry::id>;
constexpr auto label = refql::field<^^entry::label>;
constexpr auto team = refql::field<^^entry::team>;
constexpr int cardinality = 100000;
inline const std::string payload = "an owning string beyond small string optimization";

struct parameters
{
    const std::string* text = nullptr;
    int number = 0;
    bool has_number = true;
};

} // namespace bench

#endif // REFQL_BENCHMARK_DATASET_H
