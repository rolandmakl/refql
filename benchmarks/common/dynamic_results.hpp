#ifndef REFQL_BENCHMARK_DYNAMIC_RESULTS_H
#define REFQL_BENCHMARK_DYNAMIC_RESULTS_H

#include "comparisons.hpp"

namespace bench {

inline void dynamic_results(db_type& db)
{
    for (int n : {1, 1000, cardinality}) {
        auto base = refql::select<entry>().where(id <= n).order_by(id.ascending());
        for (bool text : {false, true}) {
            auto query = take(base.project(take(base.resolve("id")), take(base.resolve(text ? "label" : "team"))));
            auto measure = [&](std::string mode, auto execute) {
                auto name = "projection/" + mode + (text ? "/text/" : "/integers/") + std::to_string(n);
                benchmark::RegisterBenchmark(name, [&db, query, execute, text, n](benchmark::State& state) {
                    {
                        auto rows = take(execute(db, query));
                        check(int(rows.size()) == n);
                        int i = 0;
                        for (const auto& row : rows) {
                            auto values = row.values();
                            check(values.size() == 2 && std::get<0>(values[0]) == i + 1);
                            check(text ? std::get<2>(values[1]) == payload : std::get<1>(values[1]) == i % 10 + 1);
                            ++i;
                        }
                        check(i == n);
                    }
                    for (auto _ : state) {
                        auto rows = take(execute(db, query));
                        benchmark::DoNotOptimize(rows);
                    }
                    state.SetItemsProcessed(state.iterations() * n);
                })->UseRealTime();
            };
            measure("owning", [](auto& db, const auto& q) { return refql::execute(db, q); });
            measure("batch", [](auto& db, const auto& q) { return refql::execute_batch(db, q); });
        }
    }
}

namespace lookup_fixture {

// A synthetic reader isolates field access. The unselected string keeps
// the variant size representative of a mixed record even for narrow reads.
struct record
{
    int f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15;
    int f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29, f30, f31;
    std::string label;
};

struct reader { int number; };

template<class T>
refql::result<T> read_value(const reader& row, int i)
{
    if constexpr (std::same_as<T, int>)
        return row.number + i;
    else
        return payload;
}

inline void lookups()
{
    using field = refql::dynamic_field<record>;
    for (int width : {2, 8, 16, 32}) {
        auto measure = [width](std::string name, auto selectors) {
            benchmark::RegisterBenchmark("projection/" + name + "/" + std::to_string(width),
                [width, selectors](benchmark::State& state) {
                    std::vector<field> fields;
                    for (int i = width - 1; i >= 0; --i)
                        fields.push_back(take(field::resolve("f" + std::to_string(i))));
                    auto query = take(refql::select<record>().project(fields));
                    auto keys = selectors(query.projection, fields);
                    std::vector<refql::dynamic_row<record>> rows;
                    for (int i = 0; i < 2048; ++i)
                        rows.push_back(take(query.projection.decode(reader{i})));
                    for (int i = 0; i < width; ++i)
                        check(&take(rows.front().get_ref(keys[i])).get() == &rows.front().values()[i]);
                    for (auto _ : state) {
                        for (const auto& row : rows) {
                            for (auto key : keys) {
                                auto value = row.get_ref(key);
                                if (!value)
                                    throw std::runtime_error("missing projection field");
                                auto* address = &value->get();
                                benchmark::DoNotOptimize(address);
                            }
                        }
                    }
                    state.SetItemsProcessed(state.iterations() * rows.size() * width);
                })->UseRealTime();
        };
        measure("fields", [](const auto&, const auto& fields) { return fields; });
        measure("slots", [](const auto& projection, const auto& fields) {
            using slot = typename decltype(projection.locate(fields.front()))::value_type;
            std::vector<slot> slots;
            for (auto f : fields)
                slots.push_back(take(projection.locate(f)));
            return slots;
        });
    }
}

} // namespace lookup_fixture
} // namespace bench

#endif // REFQL_BENCHMARK_DYNAMIC_RESULTS_H
