#pragma once

#include "../common/comparisons.hpp"

#include <cerrno>
#include <unordered_map>

namespace bench {

using ids = std::vector<std::int64_t>;

// Independent native control for this fixed one-text-column fixture. The
// native_command owns the named statement "bench" throughout the measurement.
inline ids native_inserts(PGconn* db, native_command& stmt, const std::vector<generated>& data, bool pipeline)
{
    ids keys;
    keys.reserve(data.size());
    if (!pipeline) {
        for (const auto& row : data)
            stmt.execute({&row.label, 0, false}, [&](native_row returned) { keys.push_back(returned.key()); });
        return keys;
    }
    check(PQsetnonblocking(db, 1) == 0 && PQenterPipelineMode(db));
    constexpr auto width = refql::postgres::pipelined{}.window;
    for (std::size_t i = 0; i < data.size(); i += width) {
        const auto end = std::min(i + width, data.size());
        for (auto j = i; j < end; ++j) {
            const char* text = data[j].label.data();
            int length = static_cast<int>(data[j].label.size()), format = 1;
            check(PQsendQueryPrepared(db, "bench", 1, &text, &length, &format, 1));
        }
        check(PQsendPipelineSync(db));
        for (;;) {
            int flushing = PQflush(db);
            check(flushing >= 0);
            if (PQisBusy(db)) {
                const int socket = PQsocket(db);
                check(socket >= 0);
                const auto deadline = PQgetCurrentTimeUSec() + 30'000'000;
                int ready;
                do {
                    ready = PQsocketPoll(socket, 1, flushing, deadline);
                } while (ready < 0 && errno == EINTR);
                check(ready > 0 && PQconsumeInput(db));
                continue;
            }
            std::unique_ptr<PGresult, decltype(&PQclear)> result(PQgetResult(db), PQclear);
            if (!result) {
                check(PQstatus(db) == CONNECTION_OK);
                continue;
            }
            if (PQresultStatus(result.get()) == PGRES_PIPELINE_SYNC)
                break;
            check(PQresultStatus(result.get()) == PGRES_TUPLES_OK && PQntuples(result.get()) == 1);
            keys.push_back(native_row{result.get(), 0}.key());
        }
        check(keys.size() == end);
    }
    check(PQexitPipelineMode(db) && PQsetnonblocking(db, 0) == 0);
    return keys;
}

inline void measure_inserts(benchmark::State& state, db_type& db, int n, auto insert, bool count_only = false)
{
    std::vector<generated> data;
    data.reserve(n);
    for (int i = 0; i < n; ++i)
        data.push_back({-1, payload + std::to_string(i)});

    for (auto _ : state) {
        auto tx = take(db.begin_transaction());
        auto keys = insert(data);
        take(tx.commit());
        state.PauseTiming();
        {
            auto rows = take(refql::list<generated>(db));
            check(rows.size() == data.size());
            check(keys.size() == (count_only ? 0 : data.size()));
            std::unordered_map<std::string, std::int64_t> by_label;
            for (auto& row : rows)
                check(by_label.emplace(std::move(row.label), row.id).second);
            for (std::size_t i = 0; i < data.size(); ++i) {
                auto id = by_label.at(data[i].label);
                check(data[i].id == -1 && (keys.empty() || id == keys[i]));
            }
            take(db.execute("DELETE FROM " + table("generated")));
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * n);
}

inline void pipelines(db_type& db)
{
    for (int n : {100, 1000, 10000}) {
        auto add = [&](std::string mode, auto run) {
            auto name = "pipeline/" + mode + "/" + std::to_string(n);
            benchmark::RegisterBenchmark(name, [&db, n, run](benchmark::State& state) {
                run(state, db, n);
            })->UseRealTime()->Iterations(1);
        };
        for (bool piped : {false, true}) {
            add(piped ? "native/pipelined" : "native/sequential", [piped](auto& state, auto& db, int n) {
                native_command stmt(db, "INSERT INTO " + table("generated") + " (label) VALUES ($1) RETURNING id", true);
                measure_inserts(state, db, n, [&](const auto& data) {
                    return native_inserts(db.handle(), stmt, data, piped);
                });
            });
        }
        add("api/sequential", [](auto& state, auto& db, int n) {
            auto plan = take(refql::prepare_insert_many<generated>(db, n));
            measure_inserts(state, db, n, [&](const auto& data) { return take(plan.execute(data)); });
        });
        auto prepared = [&](std::string name, auto policy) {
            add(name, [policy](auto& state, auto& db, int n) {
                auto plan = take(refql::prepare_insert_many<generated>(db, n, policy));
                measure_inserts(state, db, n, [&](const auto& data) { return take(plan.execute(data)); });
            });
        };
        prepared("api/pipelined", refql::postgres::pipelined{});
        prepared("api/prepared_set", refql::policy_set{refql::postgres::pipelined{}});
        auto once = [&](std::string name, auto policy) {
            add(name, [policy](auto& state, auto& db, int n) {
                measure_inserts(state, db, n, [&](const auto& data) {
                    return take(refql::insert_many(db, data, policy));
                });
            });
        };
        once("api/once", refql::postgres::pipelined{});
        once("api/once_set", refql::policy_set{refql::postgres::pipelined{}});
        add("api/count", [](auto& state, auto& db, int n) {
            measure_inserts(state, db, n, [&](const auto& data) {
                check(take(refql::insert_many_without_keys(db, data)) == n);
                return ids{};
            }, true);
        });
        if (n == 10000)
            for (std::size_t width : {8, 16, 32, 64, 128})
                prepared("window/" + std::to_string(width), refql::postgres::pipelined{width});
    }
}

} // namespace bench
