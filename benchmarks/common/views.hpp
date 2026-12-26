#ifndef REFQL_BENCHMARK_VIEWS_H
#define REFQL_BENCHMARK_VIEWS_H

#include <random>

#include "comparisons.hpp"

namespace bench {

struct refql_bench_attachment
{
    [[=refql::primary_key{}]] int id;
    std::optional<std::string> label;
    std::vector<std::byte> content;
    bool operator==(const refql_bench_attachment&) const = default;
};

enum class scan_mode { eager, stream, view };
enum class view_work { small, inspect, hash, retain };

inline void scan_views(benchmark::State& state, db_type& db, scan_mode mode, view_work work)
{
    using record = refql_bench_attachment;
    const bool small = work == view_work::small;
    const int count = small ? 4096 : 128;
    const int size = small ? 32 : 65536;
    const auto query = refql::select<record>();
    auto tx = take(db.begin_transaction());
    take(refql::create_table<record>(db));

    // Incompressible input makes PostgreSQL transfer the full binary payload.
    std::mt19937 random(17);
    std::vector<record> input(count);
    auto inspect = [work](const auto& row) {
        auto bytes = std::span<const std::byte>(row.content);
        std::size_t sum = row.id + (row.label ? row.label->size() : 0) + bytes.size();
        if (work == view_work::hash)
            sum += std::hash<std::string_view>{}({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        return sum;
    };
    std::size_t expected = 0;
    for (int i = 0; i < count; ++i) {
        auto& row = input[i];
        row.id = i + 1;
        if (i % 3)
            row.label = small ? "short" : payload;
        row.content.resize(size);
        for (auto& byte : row.content)
            byte = static_cast<std::byte>(random() & 255);
        expected += inspect(row);
    }
    take(refql::insert_many(db, input, refql::without_keys | refql::batch_size{32}));

    auto scan = [&] {
        std::size_t sum = 0;
        std::vector<record> kept;
        if (work == view_work::retain)
            kept.reserve(count / 16);
        auto consume = [&](auto& row) {
            sum += inspect(row);
            if (work == view_work::retain && row.id % 16 == 0) {
                if constexpr (std::same_as<std::remove_cvref_t<decltype(row)>, record>)
                    kept.push_back(std::move(row));
                else
                    kept.push_back(refql::own(row));
            }
        };
        if (mode == scan_mode::eager) {
            auto rows = take(refql::execute(db, query));
            for (auto& row : rows)
                consume(row);
        } else if (mode == scan_mode::stream) {
            auto cursor = take(refql::stream(db, query));
            while (auto row = take(cursor.next()))
                consume(*row);
        } else {
            take(refql::for_each_view(db, query, consume));
        }
        return std::pair(sum, std::move(kept));
    };
    {
        auto [sum, kept] = scan();
        check(sum == expected);
        check(kept.size() == (work == view_work::retain ? std::size_t(count / 16) : 0));
        for (auto& row : kept)
            check(row == input.at(row.id - 1));
    }
    for (auto _ : state) {
        auto result = scan();
        benchmark::DoNotOptimize(result);
    }
    state.SetItemsProcessed(state.iterations() * count);
    state.SetBytesProcessed(state.iterations() * count * size);
    take(tx.rollback());
}

inline void views(db_type& db)
{
    auto add = [&](std::string task, view_work work) {
        auto run = [&](std::string name, scan_mode mode) {
            benchmark::RegisterBenchmark("views/" + task + "/" + name, scan_views,
                                         std::ref(db), mode, work)->UseRealTime()->Iterations(5);
        };
        run("eager", scan_mode::eager);
        run("stream", scan_mode::stream);
        run("borrow", scan_mode::view);
    };
    add("small", view_work::small);
    add("inspect", view_work::inspect);
    add("hash", view_work::hash);
    add("retain", view_work::retain);
}

} // namespace bench

#endif // REFQL_BENCHMARK_VIEWS_H
