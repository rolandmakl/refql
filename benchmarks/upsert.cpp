#include "common/dataset.hpp"
#include "backend.hpp"

namespace bench {

struct m26_stock
{
    [[=refql::primary_key{}]] int id;
    int quantity;
    int revision;
};

constexpr auto quantity = refql::field<^^m26_stock::quantity>;
constexpr auto revision = refql::field<^^m26_stock::revision>;
constexpr int requests = 4096;
enum class outcome { insert, update, skip };

auto typed(m26_stock input)
{
    return refql::upsert(input)
        .set(quantity, quantity + refql::excluded(quantity))
        .set(revision, refql::excluded(revision))
        .where(revision < refql::excluded(revision))
        .returning(quantity);
}

auto dynamic(m26_stock input)
{
    auto q = take(refql::dynamic_upsert(input, "id"));
    auto stored = take(q.resolve_as<int>("quantity"));
    auto incoming = take(q.resolve_excluded_as<int>("quantity"));
    auto version = take(q.resolve("revision"));
    auto proposed = take(q.resolve_excluded("revision"));
    take(q.set("quantity", stored + incoming));
    take(q.set(version, proposed));
    q.where(take(version.less(proposed)));
    return std::move(q).returning(quantity);
}

std::string statement(bool checked)
{
    std::string sql = "INSERT INTO ";
    sql += schema;
    sql += "m26_stock AS dest (id, quantity, revision) VALUES ";
    sql += p1[0] == '$' ? "($1, $2, $3)" : "(?1, ?2, ?3)";
    sql += " ON CONFLICT (id) DO UPDATE SET quantity = ";
    sql += checked ? "refql_i32(refql_i32(dest.quantity) + refql_i32(excluded.quantity))"
                   : "dest.quantity + excluded.quantity";
    sql += ", revision = excluded.revision WHERE dest.revision < excluded.revision RETURNING quantity";
    return sql;
}

std::vector<int> execute_sql(driver_command& command, m26_stock input)
{
    std::vector<int> rows;
    command.execute([&](auto& writer) {
        take(bind_value(writer, 1, input.id));
        take(bind_value(writer, 2, input.quantity));
        take(bind_value(writer, 3, input.revision));
    }, [&](const auto& row) { rows.push_back(take(read_value<int>(row, 0))); });
    return rows;
}

// Every repetition starts with a new table. Distinct keys keep the outcome
// stable throughout the timed loop, including inserts and skipped updates.
void measure(benchmark::State& state, db_type& db, outcome branch, auto run)
{
    auto tx = take(db.begin_transaction());
    take(refql::create_table<m26_stock>(db));
    take(db.execute("WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<100000)"
                    " INSERT INTO m26_stock SELECT i, i%50, 2 FROM seq"));
    const int first = branch == outcome::insert ? cardinality + 1 : 1;
    std::vector<m26_stock> inputs;
    inputs.reserve(requests);
    for (int i = first; i < first + requests; ++i)
        inputs.push_back({i, 1 + i % 7, branch == outcome::skip ? 1 : 3});

    run(inputs, [&](auto execute) {
        int n = 0;
        for (auto _ : state) {
            auto result = execute(n);
            const auto& input = inputs[n++];
            int expected = input.quantity + (branch == outcome::update ? input.id % 50 : 0);
            check(branch == outcome::skip ? result.empty() : result.size() == 1 && result.front() == expected);
            benchmark::DoNotOptimize(result);
        }
        check(n == requests);
    });
    state.SetItemsProcessed(state.iterations());

    // Verify both stored columns independently of RETURNING, outside timing.
    auto key = refql::field<^^m26_stock::id>;
    auto saved = take(refql::execute(db, refql::select<m26_stock>()
        .where(key.between(first, first + requests - 1)).order_by(key.ascending())));
    check(saved.size() == inputs.size());
    for (std::size_t n = 0; n < saved.size(); ++n) {
        const auto input = inputs[n];
        int total = branch == outcome::insert ? 0 : input.id % 50;
        if (branch != outcome::skip) total += input.quantity;
        check(saved[n].id == input.id && saved[n].quantity == total
              && saved[n].revision == (branch == outcome::skip ? 2 : 3));
    }
    take(tx.rollback());
}

void workload(db_type& db, outcome branch, std::string name, bool prepared)
{
    const auto prefix = "upsert/" + name + (prepared ? "/prepared/" : "/once/");
    auto add = [&](std::string mode, auto run) {
        benchmark::RegisterBenchmark(prefix + mode, [=, &db](benchmark::State& state) {
            measure(state, db, branch, run);
        })->Iterations(requests)->UseRealTime();
    };

    auto manual = [&](std::string mode, bool checked, bool direct) {
        add(mode, [=, &db](const auto& inputs, auto time) {
            auto sql = statement(checked);
            if (prepared || direct) {
                driver_command command(db, sql, prepared);
                time([&](int i) { return execute_sql(command, inputs[i]); });
            } else {
                // Match refql's prepare, execute and close lifecycle.
                time([&](int i) {
                    driver_command command(db, sql, true);
                    return execute_sql(command, inputs[i]);
                });
            }
        });
    };
    manual("sql", false, false);
    if constexpr (p1[0] == '?') manual("sql_checked", true, false);
    else if (!prepared) manual("sql_direct", false, true);

    auto mapped = [&](std::string mode, auto build) {
        add(mode, [=, &db](const auto& inputs, auto time) {
            if (prepared) {
                std::vector<decltype(build(inputs.front()))> commands;
                commands.reserve(inputs.size());
                for (auto input : inputs) commands.push_back(build(input));
                auto plan = take(refql::prepare_insert(db, commands.front()));
                time([&](int i) { return take(plan.execute(commands[i])); });
            } else {
                time([&](int i) { return take(refql::execute(db, build(inputs[i]))); });
            }
        });
    };
    mapped("typed", typed);
    mapped("dynamic", dynamic);
}

} // namespace bench

int main(int argc, char** argv) try
{
    using namespace bench;
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
    database storage("memory");
    for (bool prepared : {true, false}) {
        workload(storage.db, outcome::insert, "insert", prepared);
        workload(storage.db, outcome::update, "update", prepared);
        workload(storage.db, outcome::skip, "skip", prepared);
    }
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
