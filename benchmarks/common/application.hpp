#ifndef REFQL_BENCHMARK_APPLICATION_H
#define REFQL_BENCHMARK_APPLICATION_H

#include "comparisons.hpp"

namespace bench {

// Both implementations receive the same application inputs. The native
// builder handles this fixture only and never appends a caller's SQL.
struct filters
{
    int upper;
    std::optional<std::string_view> label;
    std::string_view sort;
    bool descending;
};

inline std::vector<entry> native_filter(db_type& db, const filters& input)
{
    std::string sql = "SELECT id, team, label FROM " + table("entry") + " WHERE ";
    std::optional<std::string> owned(input.label);
    if (owned) {
        sql += "label = ";
        sql += p1;
        sql += " AND ";
    }
    sql += "id <= ";
    sql += owned ? p2 : p1;
    if (input.sort == "id")
        sql += " ORDER BY id";
    else if (input.sort == "team")
        sql += " ORDER BY team";
    else if (input.sort == "label")
        sql += " ORDER BY label";
    else
        throw std::runtime_error("unknown sort field");
    sql += input.descending ? " DESC" : " ASC";

    native_command cmd(db, std::move(sql), false);
    std::vector<entry> rows;
    cmd.execute({owned ? &*owned : nullptr, input.upper}, [&](native_row row) {
        if (rows.empty())
            row.layout(rows);
        rows.push_back(row.checked_entry());
    });
    return rows;
}

inline std::vector<entry> api_filter(db_type& db, const filters& input)
{
    auto query = refql::dynamic_select<entry>();
    if (input.label)
        query.where(label == *input.label);
    query.where(id <= input.upper);
    auto field = take(query.resolve(input.sort));
    query.order_by(input.descending ? field.descending() : field.ascending());
    return take(refql::execute(db, query));
}

inline void application(db_type& db)
{
    for (int n : {1, 1000, cardinality}) {
        auto register_path = [&](std::string name, auto read) {
            benchmark::RegisterBenchmark("application/" + name + "/" + std::to_string(n),
                [&, n, read](benchmark::State& state) {
                    const filters inputs[] = {{n, std::nullopt, "id", false}, {n, payload, "id", true}};
                    for (auto& input : inputs) {
                        auto rows = read(db, input);
                        check(int(rows.size()) == n);
                        for (int i = 0; i < n; ++i) {
                            const int key = input.descending ? n - i : i + 1;
                            check(rows[i] == entry{key, (key - 1) % 10 + 1, payload});
                        }
                    }
                    for (auto _ : state) {
                        for (auto& input : inputs) {
                            auto rows = read(db, input);
                            benchmark::DoNotOptimize(rows);
                        }
                    }
                    state.SetItemsProcessed(state.iterations() * 2 * n);
                })->UseRealTime();
        };
        register_path("native", native_filter);
        register_path("api", api_filter);
    }
}

} // namespace bench

#endif // REFQL_BENCHMARK_APPLICATION_H
