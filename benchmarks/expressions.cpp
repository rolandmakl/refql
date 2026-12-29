#include "common/dataset.hpp"
#include "backend.hpp"

#include <numeric>

namespace bench {

struct m25_sale
{
    [[=refql::primary_key{}]] int id;
    int units;
    std::optional<int> price;
};

constexpr auto key = refql::field<^^m25_sale::id>;
constexpr auto units = refql::field<^^m25_sale::units>;
constexpr auto price = refql::field<^^m25_sale::price>;
using total = std::optional<std::int64_t>;

void fixture(db_type& db)
{
    take(refql::create_table<m25_sale>(db));
    take(db.execute("WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<100000)"
                    " INSERT INTO m25_sale SELECT i, i%50, CASE WHEN i%7<>0 THEN i%100 END FROM seq"));
    take(db.execute("ANALYZE m25_sale"));
}

// All paths produce the same owning vector. Validate every value outside
// the timed loop, including the NULL fallback and aggregate result.
template<class T>
void measure(benchmark::State& state, int count, const std::vector<T>& expected, auto read)
{
    check(read() == expected);
    for (auto _ : state) {
        auto result = read();
        benchmark::DoNotOptimize(result);
    }
    state.SetItemsProcessed(state.iterations() * count);
}

template<bool Reduce>
void workload(db_type& db, int count)
{
    using result_type = std::conditional_t<Reduce, total, int>;
    std::vector<result_type> expected;
    std::int64_t sum = 0;
    for (int i = 1; i <= count; ++i) {
        auto value = (i % 50 + 2) * (i % 7 ? i % 100 : 3);
        if constexpr (Reduce) sum += value;
        else expected.push_back(value);
    }
    if constexpr (Reduce) expected.push_back(sum);

    auto name = std::string(Reduce ? "expressions/sum/" : "expressions/rows/") + std::to_string(count) + "/";
    benchmark::RegisterBenchmark(name + "sql", [=, &db](benchmark::State& state) {
        std::string expr = std::string("(units + ") + p1 + ") * COALESCE(price, " + p2 + ")";
        if constexpr (Reduce) expr = "SUM(" + expr + ")";
        auto sql = "SELECT " + expr + " FROM m25_sale WHERE id <= " + (p1[0] == '$' ? "$3" : "?");
        if constexpr (!Reduce) sql += " ORDER BY id";
        driver_command stmt(db, sql, true);
        measure(state, count, expected, [&] {
            std::vector<result_type> rows;
            // Match the exact count available from PostgreSQL's buffered result.
            if constexpr (p1[0] == '$') rows.reserve(expected.size());
            stmt.execute([&](auto& writer) {
                take(bind_value(writer, 1, 2));
                take(bind_value(writer, 2, 3));
                take(bind_value(writer, 3, count));
            }, [&](const auto& row) {
                rows.push_back(take(read_value<result_type>(row, 0)));
            });
            return rows;
        });
    })->UseRealTime();

    auto compare = [&](std::string mode, auto base, auto x, auto y) {
        auto amount = (x + 2) * refql::coalesce(y, 3);
        auto q = [&] {
            if constexpr (Reduce) return base.where(key <= count).project(refql::sum(amount));
            else return base.where(key <= count).order_by(key.ascending()).project(amount);
        }();
        benchmark::RegisterBenchmark(name + mode, [=, &db](benchmark::State& state) {
            auto plan = take(refql::prepare_select(db, q));
            measure(state, count, expected, [&] { return take(plan.execute(q)); });
        })->UseRealTime();
        if (count == 32)
            benchmark::RegisterBenchmark(name + mode + "_once", [=, &db](benchmark::State& state) {
                measure(state, count, expected, [&] { return take(refql::execute(db, q)); });
            })->UseRealTime();
    };
    compare("typed", refql::select<m25_sale>(), units, price);
    auto dynamic = refql::dynamic_select<m25_sale>();
    compare("dynamic", dynamic, take(dynamic.resolve_as<int>("units")),
            take(dynamic.resolve_as<std::optional<int>>("price")));

    if constexpr (Reduce) {
        benchmark::RegisterBenchmark(name + "host", [=, &db](benchmark::State& state) {
            auto q = refql::select<m25_sale>().where(key <= count).project(units, price);
            auto plan = take(refql::prepare_select(db, q));
            measure(state, count, expected, [&] {
                auto rows = take(plan.execute(q));
                auto value = std::accumulate(rows.begin(), rows.end(), std::int64_t{},
                    [](auto sum, const auto& row) {
                        auto [n, p] = row;
                        return sum + (n + 2) * p.value_or(3);
                    });
                return std::vector<total>{value};
            });
        })->UseRealTime();
    }
}

} // namespace bench

int main(int argc, char** argv) try
{
    using namespace bench;
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
    database storage("memory");
    auto tx = take(storage.db.begin_transaction());
    fixture(storage.db);
    for (int count : {32, cardinality}) {
        workload<false>(storage.db, count);
        workload<true>(storage.db, count);
    }
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    take(tx.rollback());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
