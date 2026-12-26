#ifndef REFQL_BENCHMARK_ORDERED_PAGES_H
#define REFQL_BENCHMARK_ORDERED_PAGES_H

#include "comparisons.hpp"

namespace bench {

struct [[=refql::composite_index{"team", "id"}]] refql_bench_page
{
    [[=refql::primary_key{}]] int id;
    int team;
    std::string label;
    [[=refql::indexed{}]] int ranking;
};

struct [[=refql::composite_index{refql::desc("team"), "id"},
         =refql::composite_index{refql::desc("score"), "id"}]] refql_bench_seek
{
    [[=refql::primary_key{}]] int id;
    int team;
    std::optional<int> score;
    std::string label;
};

inline void directional_pages(db_type& db)
{
    using record = refql_bench_seek;
    constexpr auto score = refql::field<^^record::score>;
    constexpr auto team = refql::field<^^record::team>;
    constexpr auto key = refql::field<^^record::id>;
    auto add = [&](std::string mode, int last, auto build) {
        benchmark::RegisterBenchmark("directional_pages/" + mode,
            [&db, last, build](benchmark::State& state) {
                auto tx = take(db.begin_transaction());
                take(refql::create_table<record>(db));
                take(db.execute("INSERT INTO " + table("seek")
                    + " SELECT id, team, NULLIF(team, 10), label FROM " + table("entry")));
                take(db.execute("ANALYZE " + table("seek")));
                auto rows = take(refql::execute(db, build()));
                check(rows.size() == 50);
                for (int i = 0; i < 50; ++i) {
                    const int expected = last + 10 * (i + 1);
                    const int group = (expected - 1) % 10 + 1;
                    check(rows[i].id == expected && rows[i].team == group && rows[i].label == payload
                          && (group == 10 ? !rows[i].score : rows[i].score == group));
                }
                for (auto _ : state) {
                    auto page = take(refql::execute(db, build()));
                    benchmark::DoNotOptimize(page);
                }
                state.SetItemsProcessed(state.iterations() * 50);
                take(tx.rollback());
            })->Iterations(50)->UseRealTime();
    };
    for (bool early : {true, false}) {
        const std::string depth = early ? "early/" : "deep/";
        const int group = early ? 10 : 1;
        const int last = early ? 10 : 50001;
        add(depth + "mixed_or", last, [=] {
            return refql::select<record>().where(team < group || (team == group && key > last))
                .order_by(team.descending(), key.ascending()).limit(50);
        });
        add(depth + "mixed_seek", last, [=] {
            return refql::select<record>().order_by(team.descending()).keyset()
                .after(record{last, group, {}, {}}).limit(50);
        });
        const int value = early ? 9 : 1;
        const int cursor = early ? 9 : 50001;
        add(depth + "nullable_or", cursor, [=] {
            return refql::select<record>().where(score < value || score.is_null() || (score == value && key > cursor))
                .order_by(score.descending(), key.ascending()).limit(50);
        });
        add(depth + "nullable_seek", cursor, [=] {
            return refql::select<record>().order_by(score.descending()).keyset()
                .after(record{cursor, value, value, {}}).limit(50);
        });
    }
    add("null/or", 50000, [=] {
        return refql::select<record>().where(score.is_null() && key > 50000)
            .order_by(score.descending(), key.ascending()).limit(50);
    });
    add("null/seek", 50000, [=] {
        return refql::select<record>().order_by(score.descending()).keyset()
            .after(record{50000, 10, {}, {}}).limit(50);
    });
}

inline void ordered_pages(db_type& db)
{
    directional_pages(db);
    using record = refql_bench_page;
    constexpr auto rank = refql::field<^^record::ranking>;
    constexpr auto group = refql::field<^^record::team>;
    constexpr auto key = refql::field<^^record::id>;

    auto add = [&](std::string mode, bool composite, bool first, auto build) {
        benchmark::RegisterBenchmark("ordered_pages/" + mode,
            [&db, composite, first, build](benchmark::State& state) {
                auto tx = take(db.begin_transaction());
#ifdef REFQL_BENCH_PIPELINE
                auto ddl = refql::postgres::schema_sql<record>();
#else
                auto ddl = refql::sqlite::schema_sql<record>();
#endif
                check(ddl.size() == 3);
                if (!composite)
                    ddl.pop_back();
                for (auto& statement : ddl)
                    take(db.execute(statement));
                take(db.execute("INSERT INTO " + table("page") + " SELECT id, team, label, 100001-id FROM "
                                + table("entry")));
                take(db.execute("ANALYZE " + table("page")));
                auto rows = take(refql::execute(db, build()));
                check(rows.size() == 50);
                for (int i = 0; i < 50; ++i) {
                    int expected = first ? 100000 - i : 50010 + 10 * i;
                    check(rows[i].id == expected && rows[i].team == (expected - 1) % 10 + 1
                          && rows[i].label == payload && rows[i].ranking == 100001 - expected);
                }
                for (auto _ : state) {
                    auto page = take(refql::execute(db, build()));
                    benchmark::DoNotOptimize(page);
                }
                state.SetItemsProcessed(state.iterations() * 50);
                take(tx.rollback());
            })->Iterations(50)->UseRealTime();
    };

    add("indexed_sort", false, true, [=] {
        return refql::select<record>().order_by(rank.ascending()).limit(50);
    });
    auto seek = [=] {
        return refql::select<record>().order_by(group.ascending()).keyset()
            .after(record{50000, 10, {}, 50001}).limit(50);
    };
    add("unindexed", false, false, seek);
    add("composite", true, false, seek);
    add("dynamic", true, false, [] {
        auto query = refql::dynamic_select<record>();
        query.order_by(take(query.resolve("team")).ascending());
        return take(query.keyset()).after(record{50000, 10, {}, 50001}).limit(50);
    });
    add("expanded", true, false, [=] {
        return refql::select<record>().where(group > 10 || (group == 10 && key > 50000))
            .order_by(group.ascending(), key.ascending()).limit(50);
    });
}

} // namespace bench

#endif // REFQL_BENCHMARK_ORDERED_PAGES_H
