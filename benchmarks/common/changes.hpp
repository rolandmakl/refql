#ifndef REFQL_BENCHMARK_CHANGES_H
#define REFQL_BENCHMARK_CHANGES_H

#include "comparisons.hpp"

namespace bench {

enum class change_mode { loop, once, reuse, uniform, predicate };

inline void find_batches(benchmark::State& state, db_type& db, change_mode mode)
{
    std::vector<int> keys;
    for (int i = 0; i < 256; ++i)
        keys.push_back(1 + (i * 197 % 256) * 389);
    keys[1] = -1;
    keys[2] = keys[0];
    auto single = prepare_if(mode == change_mode::loop, [&] { return refql::prepare_find<entry>(db); });
    auto many = prepare_if(mode == change_mode::reuse, [&] {
        return refql::prepare_find_many<entry>(db, keys.size(), refql::batch_size{});
    });
    auto read = [&] {
        if (single) {
            std::vector<std::optional<entry>> rows;
            rows.reserve(keys.size());
            for (int key : keys)
                rows.push_back(take(single->execute(key)));
            return rows;
        }
        return take(many ? many->execute(keys) : refql::find_many<entry>(db, keys, refql::batch_size{}));
    };
    {
        auto rows = read();
        check(rows.size() == keys.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            int k = keys[i];
            check(k < 0 ? !rows[i] : rows[i] == entry{k, (k - 1) % 10 + 1, payload});
        }
    }
    for (auto _ : state) {
        auto rows = read();
        benchmark::DoNotOptimize(rows);
    }
    state.SetItemsProcessed(state.iterations() * keys.size());
}

inline void change_batches(benchmark::State& state, db_type& db, int n, bool erase, change_mode mode)
{
    const bool uniform = mode == change_mode::uniform || mode == change_mode::predicate;
    std::vector<given> rows;
    std::vector<int> keys;
    rows.reserve(n);
    keys.reserve(n);
    for (int i = 1; i <= n; ++i) {
        rows.push_back({uniform ? payload : payload + std::to_string(i), i});
        keys.push_back(i);
    }

    auto update_one = prepare_if(!erase && mode == change_mode::loop, [&] { return refql::prepare_update<given>(db); });
    auto erase_one = prepare_if(erase && mode == change_mode::loop, [&] { return refql::prepare_erase<given>(db); });
    auto update_many = prepare_if(!erase && (mode == change_mode::reuse || mode == change_mode::uniform), [&] {
        return refql::prepare_update_many<given>(db, n, refql::batch_size{});
    });
    auto erase_many = prepare_if(erase && mode == change_mode::reuse, [&] {
        return refql::prepare_erase_many<given>(db, n, refql::batch_size{});
    });

    const auto target = table("write");
    for (auto _ : state) {
        state.PauseTiming();
        take(db.execute("INSERT INTO " + target + " SELECT 'old', id FROM " + table("entry")
                        + " WHERE id <= " + std::to_string(n)));
        state.ResumeTiming();
        auto tx = take(db.begin_transaction());
        std::int64_t affected = 0;
        if (mode == change_mode::predicate) {
            constexpr auto key = refql::field<^^given::id>;
            if (erase)
                affected = take(refql::execute(db, refql::erase<given>().where(key <= n)));
            else
                affected = take(refql::execute(db, refql::update<given>()
                    .set(refql::field<^^given::label>, payload).where(key <= n)));
        } else if (mode == change_mode::loop) {
            for (const auto& row : rows)
                affected += take(erase ? erase_one->execute(row.id) : update_one->execute(row));
        } else if (erase) {
            affected = take(erase_many ? erase_many->execute(keys)
                                       : refql::erase_many<given>(db, keys, refql::batch_size{}));
        } else {
            affected = take(update_many ? update_many->execute(rows)
                                         : refql::update_many(db, rows, refql::batch_size{}));
        }
        check(affected == n);
        take(tx.commit());
        state.PauseTiming();
        {
            auto stored = take(refql::list<given>(db));
            check(erase ? stored.empty() : int(stored.size()) == n);
            for (const auto& row : stored)
                check(row.id > 0 && row.id <= n && row.label == rows[row.id - 1].label);
            take(db.execute("DELETE FROM " + target));
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * n);
}

struct [[=refql::composite_primary_key{"team", "member"}]] refql_bench_membership
{
    int member;
    int team;
    std::string label;
};

inline void composite_lookup(benchmark::State& state, db_type& db, bool prepared)
{
    using row = refql_bench_membership;
    auto tx = take(db.begin_transaction());
    take(refql::create_table<row>(db));
    take(db.execute("INSERT INTO " + table("membership")
                    + " SELECT (id-1)/10,team,label FROM " + table("entry")));
    take(db.execute("ANALYZE " + table("membership")));
    std::vector<refql::key_type_t<row>> keys;
    keys.reserve(256);
    for (int i = 0; i < 256; ++i) {
        int position = (i * 197 % 256) * 389;
        keys.emplace_back(position % 10 + 1, position / 10);
    }
    keys[1] = refql::make_key<row>(1, -1);
    keys[2] = keys[0];
    auto plan = prepare_if(prepared, [&] { return refql::prepare_find_many<row>(db, keys.size()); });
    auto read = [&] { return take(plan ? plan->execute(keys) : refql::find_many<row>(db, keys)); };
    {
        auto result = read();
        check(result.size() == keys.size());
        for (std::size_t i = 0; i < result.size(); ++i)
            check(i == 1 ? !result[i] : result[i] && refql::key_of(*result[i]) == keys[i]
                                        && result[i]->label == payload);
    }
    for (auto _ : state) {
        auto rows = read();
        benchmark::DoNotOptimize(rows);
    }
    state.SetItemsProcessed(state.iterations() * keys.size());
    take(tx.rollback());
}

inline void changes(db_type& db)
{
    auto lookup = [&](std::string mode, change_mode strategy) {
        benchmark::RegisterBenchmark("changes/find/" + mode + "/256", find_batches,
                                     std::ref(db), strategy)->UseRealTime()->Iterations(5);
    };
    for (bool reuse : {false, true})
        benchmark::RegisterBenchmark(reuse ? "composite/find/reuse/256" : "composite/find/once/256",
                                     composite_lookup, std::ref(db), reuse)->UseRealTime();
    lookup("loop", change_mode::loop);
    lookup("once", change_mode::once);
    lookup("reuse", change_mode::reuse);
    for (int n : {100, 1000, 10000}) {
        for (bool erase : {false, true}) {
            auto add = [&](std::string mode, change_mode strategy) {
                auto name = std::string(erase ? "changes/erase/" : "changes/update/") + mode + "/" + std::to_string(n);
                benchmark::RegisterBenchmark(name, change_batches, std::ref(db), n, erase, strategy)
                    ->UseRealTime()->Iterations(n == 10000 ? 1 : 3);
            };
            add("loop", change_mode::loop);
            add("once", change_mode::once);
            add("reuse", change_mode::reuse);
            if (n == 10000) {
                if (!erase)
                    add("uniform", change_mode::uniform);
                add("predicate", change_mode::predicate);
            }
        }
    }
}

} // namespace bench

#endif // REFQL_BENCHMARK_CHANGES_H
