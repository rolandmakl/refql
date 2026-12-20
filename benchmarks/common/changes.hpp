#pragma once

#include "comparisons.hpp"

namespace bench {

enum class change_mode { loop, once, reuse };

inline void change_batches(benchmark::State& state, db_type& db, int n, bool erase, change_mode mode)
{
    std::vector<given> rows;
    std::vector<int> keys;
    rows.reserve(n);
    keys.reserve(n);
    for (int i = 1; i <= n; ++i) {
        rows.push_back({payload + std::to_string(i), i});
        keys.push_back(i);
    }

    auto update_one = prepare_if(!erase && mode == change_mode::loop, [&] { return refql::prepare_update<given>(db); });
    auto erase_one = prepare_if(erase && mode == change_mode::loop, [&] { return refql::prepare_erase<given>(db); });
    auto update_many = prepare_if(!erase && mode == change_mode::reuse, [&] {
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
        if (mode == change_mode::loop) {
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

inline void changes(db_type& db)
{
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
        }
    }
}

} // namespace bench
