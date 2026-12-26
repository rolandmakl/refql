#ifndef REFQL_BENCHMARK_WORKLOADS_H
#define REFQL_BENCHMARK_WORKLOADS_H

#include "application.hpp"
#include "dynamic_results.hpp"
#include "ordered_pages.hpp"
#include "prepared.hpp"
#include "group_sizes.hpp"
#include "changes.hpp"
#include "views.hpp"
#ifdef REFQL_BENCH_PIPELINE
#include "../postgres/pipeline.hpp"
#include "../postgres/copy.hpp"
#elif defined(REFQL_BENCH_ROWID)
#include "../sqlite/rowid.hpp"
#endif

namespace bench {

inline void setup(db_type& db)
{
    auto tx = take(db.begin_transaction());
    take(refql::create_table<refql_bench_team>(db));
    take(refql::create_table<entry>(db));
    take(refql::create_table<given>(db));
    take(refql::create_table<generated>(db));
    take(refql::create_table<refql_bench_wide>(db));
    take(db.execute("INSERT INTO " + table("team") + " VALUES (1),(2),(3),(4),(5),(6),(7),(8),(9),(10)"));
    // The string literal is fixed fixture data. All measured operands are bound.
    take(db.execute("WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i < "
                    + std::to_string(cardinality) + ") INSERT INTO " + table("entry")
                    + " SELECT i,(i-1)%10+1,'" + payload + "' FROM seq"));
    take(tx.commit());
}

inline void cleanup(db_type& db)
{
    for (auto name : {"entry", "team", "write", "generated", "wide"})
        take(db.execute("DROP TABLE " + table(name)));
}

inline void consume(db_type& db, const auto& query, bool first, int size)
{
    auto cursor = take(refql::stream(db, query));
    int count = 0;
    while (auto row = take(cursor.next())) {
        ++count;
        if (first)
            break;
    }
    take(cursor.close());
    check(count == (first ? 1 : size));
}

inline void pagination(db_type& db)
{
    // Same 50 records with a known continuation near the end of the fixture.
    auto add = [&](std::string mode, auto build) {
        benchmark::RegisterBenchmark("pagination/" + mode, [&db, build](benchmark::State& state) {
            auto rows = take(refql::execute(db, build()));
            check(rows.size() == 50);
            for (int i = 0; i < 50; ++i)
                check(rows[i] == entry{90001 + i, i % 10 + 1, payload});
            for (auto _ : state) {
                auto page = take(refql::execute(db, build()));
                benchmark::DoNotOptimize(page);
            }
            state.SetItemsProcessed(state.iterations() * 50);
        })->UseRealTime();
    };
    add("offset", [] { return refql::select<entry>().order_by(id.ascending()).offset(90000).limit(50); });
    add("keyset", [] {
        return refql::select<entry>().keyset().after(entry{90000, 10, {}}).limit(50);
    });
    add("dynamic", [] {
        auto q = refql::dynamic_select<entry>();
        q.order_by(take(q.resolve("id")).ascending());
        return take(q.keyset()).after(entry{90000, 10, {}}).limit(50);
    });
}

inline void queries(db_type& db)
{
    auto run = [&]<class Q>(const std::string& name, Q query, int count) {
        benchmark::RegisterBenchmark("query/" + name, [&, query, count](benchmark::State& state) {
            check(int(take(refql::execute(db, query)).size()) == count);
            for (auto _ : state) {
                auto rows = take(refql::execute(db, query));
                benchmark::DoNotOptimize(rows);
            }
            state.SetItemsProcessed(state.iterations() * count);
        })->UseRealTime();
    };
    auto base = refql::select<entry>().where(id <= 1000).order_by(id.ascending());
    run("typed", base, 1000);
    run("dynamic", base.dynamic(), 1000);
    run("scalar", base.project(id), 1000);
    run("tuple", base.project(id, label), 1000);
    struct summary { int id; std::string label; };
    run("named", base.project<summary>(), 1000);
    run("runtime", take(base.project(take(base.resolve("id")), take(base.resolve("label")))), 1000);
    constexpr auto parent = refql::source<refql_bench_team>;
    constexpr auto parent_id = parent.column<^^refql_bench_team::id>();
    run("inner", base.inner_join(parent, team).project(id, parent_id), 1000);
    run("left", base.left_join(parent, team).project(id, parent_id), 1000);
    run("grouped", refql::select<entry>().group_by(team).having(refql::count() > 5)
        .order_by(team.ascending()).project(team, refql::count(), refql::sum(id)), 10);
    for (int n : {1, 16, 256}) {
        std::vector<int> keys;
        for (int i = 1; i <= n; ++i)
            keys.push_back(i);
        run("in/" + std::to_string(n), refql::select<entry>().where(id.in(keys)), n);
    }
    for (bool first : {false, true}) {
        benchmark::RegisterBenchmark(first ? "stream/first" : "stream/all", [&, first](benchmark::State& state) {
            auto query = refql::select<entry>().order_by(id.ascending());
            for (auto _ : state)
                consume(db, query, first, cardinality);
        })->UseRealTime();
    }
    benchmark::RegisterBenchmark("schema/single", [&](benchmark::State& state) {
        for (auto _ : state)
            check(take(refql::validate_table<entry>(db)).valid());
    })->UseRealTime();
    benchmark::RegisterBenchmark("schema/multiple", [&](benchmark::State& state) {
        for (auto _ : state)
            check(take(refql::validate_schema<entry, refql_bench_team, generated, given>(db)).valid());
    })->UseRealTime();
}

// These timed loops never touch a connection.
inline void construction()
{
    auto measure = [](std::string name, auto build) {
        benchmark::RegisterBenchmark("construct/" + name, [build](benchmark::State& state) {
            int value = 42;
            for (auto _ : state) {
                benchmark::DoNotOptimize(value);
                auto query = build(value);
                benchmark::DoNotOptimize(query);
            }
        })->UseRealTime();
    };
    auto typed = [](int n) {
        return refql::select<entry>().where((id > n && team == 1) || id == n).order_by(id.ascending());
    };
    measure("typed", typed);
    measure("dynamic", [typed](int n) { return typed(n).dynamic(); });
    measure("resolve", [](int n) { return take(refql::dynamic_field<entry>::resolve(n ? "team" : "id")); });
    measure("projection", [typed](int n) { return typed(n).project(id, label); });
    measure("owned", [](int) { return refql::select<entry>().where(label == std::string_view(payload)); });
    for (int n : {1, 16, 256}) {
        std::vector<int> values(n, 42);
        measure("in/" + std::to_string(n), [values](int) { return refql::select<entry>().where(id.in(values)); });
    }
    auto dynamic = typed(42).dynamic();
    measure("copy", [dynamic](int) { return dynamic; });
    benchmark::RegisterBenchmark("construct/move_pair", [dynamic](benchmark::State& state) {
        auto source = dynamic;
        for (auto _ : state) {
            auto other = std::move(source);
            benchmark::DoNotOptimize(other);
            source = std::move(other);
            benchmark::DoNotOptimize(source);
        }
    })->UseRealTime();
}

inline int run(int argc, char** argv) try
{
    if (argc < 2)
        throw std::runtime_error("expected storage mode");
    std::string storage = argv[1];
    if (storage != "file" && storage != "memory" && storage != "server")
        throw std::runtime_error("unknown storage mode");
    bool memory = argc == 3 && !std::string_view(argv[2]).starts_with("--");
    argv[1] = argv[0];
    --argc;
    ++argv;
    if (!memory) {
        benchmark::Initialize(&argc, argv);
        if (benchmark::ReportUnrecognizedArguments(argc, argv))
            return 1;
    }
    database fixture(storage);
    auto& db = fixture.db;
    setup(db);
    // Give filtered PostgreSQL runs the same planner statistics as a long
    // suite, without depending on when the background worker reaches entry.
    if (storage == "server")
        take(db.execute("ANALYZE " + table("entry")));
    if (memory) {
        std::string_view mode = argv[1];
        auto query = refql::select<entry>().order_by(id.ascending());
        if (mode == "eager")
            check(take(refql::execute(db, query)).size() == cardinality);
        else if (mode == "stream" || mode == "first")
            consume(db, query, mode == "first", cardinality);
        else
            check(mode == "fixture");
    } else {
        benchmark::AddCustomContext("storage", storage);
        comparisons(db);
        group_sizes(db);
        changes(db);
        views(db);
        application(db);
        dynamic_results(db);
        lookup_fixture::lookups();
        queries(db);
        ordered_pages(db);
        pagination(db);
        prepared_queries(db);
#ifdef REFQL_BENCH_PIPELINE
        pipelines(db);
        copies(db);
#elif defined(REFQL_BENCH_ROWID)
        rowid_inserts(db);
#endif
        construction();
        check(benchmark::RunSpecifiedBenchmarks() > 0);
        benchmark::Shutdown();
    }
    cleanup(db);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

} // namespace bench

#endif // REFQL_BENCHMARK_WORKLOADS_H
