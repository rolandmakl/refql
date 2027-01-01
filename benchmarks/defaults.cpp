#include "common/dataset.hpp"
#include "backend.hpp"
#include "renderer/allocations.hpp"

namespace bench {

struct m29_line
{
    [[=refql::primary_key{}]] int id;
    int price;
    [[=refql::default_value{3}]] int quantity;
    [[=refql::generated_column{refql::field<^^m29_line::price> * refql::field<^^m29_line::quantity>}]] int total;
};

constexpr auto line_id = refql::field<^^m29_line::id>;
constexpr auto price = refql::field<^^m29_line::price>;
constexpr auto total = refql::field<^^m29_line::total>;
constexpr int requests = 4096;

struct input { int key, cost; };

auto typed(input row)
{
    return refql::insert<m29_line>().set(line_id, row.key).set(price, row.cost).returning(total);
}

auto dynamic(input row)
{
    auto q = refql::dynamic_insert<m29_line>();
    take(q.set("id", row.key));
    take(q.set("price", row.cost));
    return std::move(q).returning(total);
}

auto direct(driver_command& command, input item)
{
    std::vector<int> rows;
    command.execute([&](auto& writer) {
        take(bind_value(writer, 1, item.key));
        take(bind_value(writer, 2, item.cost));
    }, [&](const auto& row) { rows.push_back(take(read_value<int>(row, 0))); });
    return rows;
}

// Match the mapped command's prepare, binary parameter checks, row
// reservation and cleanup. The input SQL itself is a fixed string.
auto manual(auto& command, input item)
{
    std::vector<int> rows;
    auto write = [&](auto& writer) -> refql::result<void> {
        if (auto bound = bind_value(writer, 1, item.key); !bound) return bound;
        return bind_value(writer, 2, item.cost);
    };
    auto read = [&](const auto& row) -> refql::result<void> {
        auto value = read_value<int>(row, 0);
        if (!value) return refql::unexpected(std::move(value.error()));
        rows.push_back(*value);
        return {};
    };
    take(execute_select(command, {{}, write, read, rows}));
    return rows;
}

auto manual_once(auto statement, input item)
{
    if constexpr (requires { consume_write_handle(std::move(statement)); }) {
        auto once = consume_write_handle(std::move(statement));
        return manual(once, item);
    } else {
        return manual(statement, item);
    }
}

// The same two parameters, omitted default, generated expression, RETURNING
// value, driver codecs and owning vector on every path. No commit in timing.
void measure(benchmark::State& state, db_type& db, auto run, bool allocations)
{
    auto tx = take(db.begin_transaction());
    take(refql::create_table<m29_line>(db));
    std::vector<input> data;
    data.reserve(requests);
    for (int i = 1; i <= requests; ++i) data.push_back({i, i % 97});
    run(data, [&](auto execute) {
        int i = 0;
        memory::counts sums{};
        for (auto _ : state) {
            if (allocations) memory::start();
            auto rows = execute(i++);
            if (allocations) {
                auto counts = memory::stop();
                sums.calls += counts.calls;
                sums.bytes += counts.bytes;
            }
            check(rows.size() == 1 && rows[0] == (i % 97) * 3);
            benchmark::DoNotOptimize(rows);
        }
        check(i == requests);
        if (allocations) {
            state.counters["allocations"] = double(sums.calls) / i;
            state.counters["bytes"] = double(sums.bytes) / i;
        }
    });
    auto rows = take(refql::execute(db, refql::select<m29_line>().order_by(line_id.ascending())));
    check(rows.size() == requests);
    int i = 0;
    for (auto& row : rows) {
        ++i;
        check(row.id == i && row.price == i % 97 && row.quantity == 3 && row.total == row.price * 3);
    }
    take(tx.rollback());
}

void workload(db_type& db, bool prepared, bool allocations)
{
    const std::string prefix = prepared ? "defaults/prepared/" : "defaults/once/";
    auto add = [&](std::string mode, auto run) {
        benchmark::RegisterBenchmark(prefix + mode, [=, &db](benchmark::State& state) {
            measure(state, db, run, allocations);
        })->Iterations(requests)->UseRealTime();
    };
    std::string sql = "INSERT INTO ";
    sql += schema;
    sql += R"("m29_line" AS dest ("id", "price") VALUES )";
    sql += p1[0] == '$' ? "($1, $2)" : "(?1, ?2)";
    sql += R"( RETURNING "total")";
    add("sql", [=, &db](const auto& data, auto time) {
        if (prepared) {
            auto command = take(db.prepare(sql));
            time([&](int i) { return manual(command, data[i]); });
        } else {
            time([&](int i) { return manual_once(take(db.prepare(sql)), data[i]); });
        }
    });
    if (!prepared) {
        add("sql_direct", [=, &db](const auto& data, auto time) {
            driver_command command(db, sql, false);
            time([&](int i) { return direct(command, data[i]); });
        });
    }
    auto mapped = [&](std::string mode, auto build) {
        add(mode, [=, &db](const auto& data, auto time) {
            if (prepared) {
                std::vector<decltype(build(data.front()))> inputs;
                inputs.reserve(requests);
                for (auto row : data) inputs.push_back(build(row));
                auto plan = take(refql::prepare_insert(db, inputs.front()));
                time([&](int i) { return take(plan.execute(inputs[i])); });
            } else {
                time([&](int i) { return take(refql::execute(db, build(data[i]))); });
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
    bool allocations = argc > 1 && std::string_view(argv[1]) == "--allocations";
    if (allocations) { --argc; ++argv; }
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
    database storage("memory");
    for (bool prepared : {true, false}) workload(storage.db, prepared, allocations);
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
