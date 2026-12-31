#include "../common/dataset.hpp"
#include "backend.hpp"
#include "allocations.hpp"
#include "../../src/sql/select.hpp"
#ifdef DB_sqlite
#include "../../src/sqlite/aggregate.hpp"
namespace driver = refql::sqlite;
#else
#include "../../src/postgres/aggregate.hpp"
namespace driver = refql::postgres;
#endif

#include <valgrind/callgrind.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <fstream>
#include <map>
#include <numeric>
#include <span>
#include <vector>

namespace {

using bench::take;
using bench::check;
using description = refql::select_description;
namespace sql = refql::sql;

struct render_item {
    [[=refql::primary_key{}]] int id;
    int units;
    int price;
    int discount;
    int a, b, c, d;
};
struct render_tag {
    [[=refql::primary_key{}]] int id;
    int score;
};
constexpr auto recent = refql::cte<render_item>;
constexpr auto recent_id = recent.column<^^render_item::id>();
constexpr auto key = refql::field<^^render_item::id>;
constexpr auto units = refql::field<^^render_item::units>;
constexpr auto price = refql::field<^^render_item::price>;
constexpr auto discount = refql::field<^^render_item::discount>;

// This adapter is the only dependency on the current description layout.
// Offline fixtures use SELECT without paging. Window sort keys are required integers.
#ifdef DB_sqlite
constexpr char prefix = '?';
constexpr auto schema = "main.";
constexpr std::size_t maximum = 32766;
#else
constexpr char prefix = '$';
constexpr auto schema = "public.";
constexpr std::size_t maximum = 65535;
#endif

auto validate(description query)
{
#ifdef DB_sqlite
    return sql::validate(query, maximum, SQLITE_MISUSE, SQLITE_TOOBIG);
#else
    return sql::validate(query, maximum, -1, -1);
#endif
}

struct output {
    std::string sql;
    std::size_t slots;
};

output render(description query)
{
    auto text = sql::select_buffer(query);
    std::size_t slot = 0;
    sql::append_select(text, query, schema, prefix, slot, driver::detail::append_aggregate,
                       [](sql::builder& out, refql::sort_term term) {
                           out.append(term.direction == refql::sort_direction::ascending ? " ASC" : " DESC");
                       });
    return {std::move(text).finish(), slot};
}

template<class Query>
auto describe(const Query& q, auto run)
{
    refql::detail::shape_only context;
    return refql::detail::with_description(q.base, q.projection, Query::scope_type::describe_sources(context), run);
}

output generate(const auto& q)
{
    return take(describe(q, [](description query) -> refql::result<output> {
        take(validate(query));
        return render(query);
    }));
}

struct bindings {
    std::vector<int> values;
};

template<class T> requires std::is_arithmetic_v<T>
refql::result<void> bind_value(bindings& out, int slot, T value)
{
    check(slot == static_cast<int>(out.values.size() + 1));
    out.values.push_back(static_cast<int>(value));
    return {};
}

using steady = std::chrono::steady_clock;
constexpr int profile_iterations = 1024;

struct experiment {
    std::string_view mode;
    std::ofstream out;
    bench::db_type* db{};
    std::map<std::string, std::pair<std::string, std::vector<int>>> controls;

    template<class Work>
    void measure(const std::string& name, Work work)
    {
        if (mode == "memory") {
            memory::start();
            auto result = work(0);
            auto count = memory::stop();
            benchmark::DoNotOptimize(result);
            out << name << '\t' << count.calls << '\t' << count.bytes << '\t'
                << count.live << '\t' << count.peak << '\n';
            return;
        }
        auto loop = [&](int n) {
            for (int i = 0; i < n; ++i) {
                auto result = work(i);
                benchmark::DoNotOptimize(result);
            }
        };
        loop(16);
        if (mode == "cache") {
            CALLGRIND_ZERO_STATS;
            CALLGRIND_TOGGLE_COLLECT;
            loop(profile_iterations);
            CALLGRIND_TOGGLE_COLLECT;
            CALLGRIND_DUMP_STATS_AT(name.c_str());
            out << name << '\t' << profile_iterations << '\n';
            return;
        }

        int n = 1;
        for (;;) {
            auto start = steady::now();
            loop(n);
            if (steady::now() - start >= std::chrono::milliseconds(8) || n >= (1 << 23)) break;
            n *= 2;
        }
        for (int sample = 0; sample < 7; ++sample) {
            auto start = steady::now();
            auto cpu = std::clock();
            loop(n);
            auto used = std::clock() - cpu;
            auto elapsed = std::chrono::duration<double>(steady::now() - start).count();
            out << name << '\t' << sample << '\t' << n << '\t' << used * 1e9 / CLOCKS_PER_SEC / n
                << '\t' << elapsed * 1e9 / n << '\n';
        }
    }

    // Execute the exact string from the isolated renderer with its captured
    // bind order. Sorting removes any dependence on engine scan order.
    void check_rows(std::string_view shape, const std::string& sql, const bindings& parameters)
    {
        bench::driver_command statement(*db, sql, true);
        std::vector<std::vector<int>> actual, expected;
        statement.execute([&](auto& writer) {
            int slot = 0;
            for (int value : parameters.values)
                take(driver::bind_value(writer, ++slot, value));
        }, [&](const auto& row) {
            auto& values = actual.emplace_back();
            int columns = take(row.column_count());
            for (int i = 0; i < columns; ++i)
                if ((shape == "window" || shape == "group") && i == 1)
                    values.push_back(static_cast<int>(take(driver::read_value<std::int64_t>(row, i))));
                else
                    values.push_back(take(driver::read_value<int>(row, i)));
        });
        if (shape == "lookup") expected = {{1}};
        else if (shape == "join") expected = {{1, 12}, {2, 22}};
        else if (shape == "group") expected = {{2, 1}, {3, 1}};
        else if (shape == "window") expected = {{1, 1}, {2, 2}};
        else if (shape == "wide") expected = {{1, 4, 10, 2, 1, 2, 3, 4}};
        else if (shape == "scalar" || shape == "case") expected = {{48}};
        else if (shape == "filter" || shape == "in8" || shape == "in64") expected = {{1}, {2}};
        else check(shape == "in0" || shape == "balanced" || shape == "deep");
        std::ranges::sort(actual);
        if (actual != expected) throw std::runtime_error("unexpected rows for " + std::string(shape));
    }

    void verify(const std::string& name, const auto& q)
    {
        auto [sql, slots] = generate(q);
        bindings parameters;
        take(refql::detail::query_writer(q.base, "renderer", q.projection)(parameters));
        check(slots == parameters.values.size());
        auto shape = name.substr(name.find('/') + 1);
        check_rows(shape, sql, parameters);
        auto [it, inserted] = controls.try_emplace(shape, sql, parameters.values);
        if (!inserted && (sql != it->second.first || parameters.values != it->second.second))
            throw std::runtime_error("SQL or binding mismatch: " + name);

        take(describe(q, [&](description query) -> refql::result<void> {
            std::size_t values = 0, tests = 0;
            for (auto program : query.expressions) {
                values += program.nodes.size_bytes();
                for (auto& test : program.conditions)
                    tests += sizeof(test) + test.predicate.size() * sizeof(refql::expression_node);
            }
            out << name << '\t' << sizeof(q) << '\t' << query.predicate.size_bytes() << '\t'
                << query.projection.size_bytes() << '\t' << values << '\t' << tests << '\t'
                << slots << '\t' << sql.size() << '\t' << sql.capacity() << '\t';
            for (int value : parameters.values) out << value << ',';
            out << '\t' << sql << '\n';
            return {};
        }));
    }

    void fixture(const std::string& name, auto build)
    {
        auto q = build(0);
        if (mode == "layout") return verify(name, q);
        measure(name + "/build", build);
        take(describe(q, [&](description query) -> refql::result<void> {
            take(validate(query));
            measure(name + "/validate", [&](int) { return validate(query); });
            measure(name + "/render", [&](int) { return render(query); });
            return {};
        }));
        measure(name + "/combined", [&](int i) { return generate(build(i)); });
    }

    void application(const std::string& name, auto build, int first, int second)
    {
        auto a = build(0), b = build(1);
        auto read = [&](auto rows, int value) { check(rows.size() == 1 && rows.front() == value); };
        read(take(refql::execute(*db, a)), first);
        read(take(refql::execute(*db, b)), second);
        measure(name + "/once", [&](int i) { return take(refql::execute(*db, i % 2 ? b : a)); });
        measure(name + "/prepare_close", [&](int) { return take(refql::prepare_select(*db, a)); });
        auto plan = take(refql::prepare_select(*db, a));
        read(take(plan.execute(a)), first);
        read(take(plan.execute(b)), second);
        measure(name + "/reuse", [&](int i) { return take(plan.execute(i % 2 ? b : a)); });
    }
};

template<bool Dynamic>
auto base()
{
    if constexpr (Dynamic) return refql::dynamic_select<render_item>();
    else return refql::select<render_item>();
}

template<bool Dynamic>
auto by_key(int input)
{
    auto q = base<Dynamic>();
    if constexpr (Dynamic) {
        auto predicate = take(take(q.resolve("id")).equal(input));
        return std::move(q).where(std::move(predicate));
    } else return q.where(key == input);
}

template<bool Dynamic, int Count, bool Balanced>
auto predicate(auto& q, int input)
{
    if constexpr (Count == 1) {
        if constexpr (Dynamic) return take(take(q.resolve("units")).greater(input));
        else return units > input;
    } else {
        constexpr int left = Balanced ? Count / 2 : Count - 1;
        return predicate<Dynamic, left, Balanced>(q, input)
            && predicate<Dynamic, Count - left, Balanced>(q, input + left);
    }
}

template<bool Dynamic>
void workloads(experiment& run)
{
    const std::string mode = Dynamic ? "dynamic/" : "typed/";
    auto lookup = [](int i) { return by_key<Dynamic>(1 + i % 2).project(key); };
    auto conditional = [](int i) {
        auto q = by_key<Dynamic>(1 + i % 2);
        auto select = [&](auto n, auto p, auto d, auto test) {
            auto amount = (n + 2) * (p - d);
            return std::move(q).project(refql::case_when(test, amount).otherwise(0));
        };
        if constexpr (Dynamic)
            return select(take(q.template resolve_as<int>("units")), take(q.template resolve_as<int>("price")),
                          take(q.template resolve_as<int>("discount")), take(take(q.resolve("units")).greater(3)));
        else return select(units, price, discount, units > 3);
    };
    if (run.mode == "db") {
        run.application(mode + "lookup", lookup, 1, 2);
        // The former typed renderer special-cased one arithmetic operation.
        // Test its result and reuse separately from exact SQL controls.
        run.application(mode + "addition", [](int i) {
            auto q = by_key<Dynamic>(1 + i % 2);
            if constexpr (Dynamic) {
                auto n = take(q.template resolve_as<int>("units"));
                return std::move(q).project(n + 2);
            } else return std::move(q).project(units + 2);
        }, 6, 3);
        run.application(mode + "case", conditional, 48, 0);
        run.application(mode + "cte_set", [](int i) {
            auto source = base<Dynamic>().where(units > 0);
            auto select = [](int v) {
                if constexpr (Dynamic) return refql::dynamic_select(recent).where(recent_id == v).project(recent_id);
                else return refql::select(recent).where(recent_id == v).project(recent_id);
            };
            return refql::with(recent.as(std::move(source)),
                               refql::union_all(select(1 + i % 2), select(0)));
        }, 1, 2);
        return;
    }
    run.fixture(mode + "lookup", lookup);
    run.fixture(mode + "filter", [](int i) {
        auto q = base<Dynamic>();
        auto test = predicate<Dynamic, 1, true>(q, i);
        return std::move(q).where(std::move(test)).project(key);
    });
    run.fixture(mode + "join", [](int i) {
        auto q = base<Dynamic>();
        auto test = predicate<Dynamic, 1, true>(q, i);
        constexpr auto tag = refql::source<render_tag>;
        return std::move(q).where(std::move(test)).inner_join(tag, key == tag.column<^^render_tag::id>())
            .project(key, tag.column<^^render_tag::score>());
    });
    run.fixture(mode + "group", [](int i) {
        auto q = base<Dynamic>();
        auto test = predicate<Dynamic, 1, true>(q, i);
        return std::move(q).where(std::move(test)).group_by(discount).having(discount > 0)
            .project(discount, refql::count());
    });
    run.fixture(mode + "window", [](int i) {
        auto q = base<Dynamic>();
        auto test = predicate<Dynamic, 1, true>(q, i);
        if constexpr (Dynamic) {
            auto spec = refql::dynamic_window(q).order_by(take(q.resolve("id")).ascending());
            return std::move(q).where(std::move(test)).project(key, refql::row_number().over(std::move(spec)));
        } else {
            auto spec = refql::window().order_by(key.ascending());
            return std::move(q).where(std::move(test)).project(key, refql::row_number().over(spec));
        }
    });
    run.fixture(mode + "wide", [](int i) {
        return by_key<Dynamic>(1 + i % 2).project(key, units, price, discount,
            refql::field<^^render_item::a>, refql::field<^^render_item::b>,
            refql::field<^^render_item::c>, refql::field<^^render_item::d>);
    });
    run.fixture(mode + "scalar", [](int i) {
        auto q = by_key<Dynamic>(1 + i % 2);
        if constexpr (Dynamic) {
            auto n = take(q.template resolve_as<int>("units"));
            auto p = take(q.template resolve_as<int>("price"));
            auto d = take(q.template resolve_as<int>("discount"));
            return std::move(q).project((n + 2) * (p - d));
        } else return std::move(q).project((units + 2) * (price - discount));
    });
    run.fixture(mode + "case", conditional);
    auto boolean = [&]<bool Balanced>() {
        run.fixture(mode + (Balanced ? "balanced" : "deep"), [](int i) {
            auto q = base<Dynamic>();
            auto test = predicate<Dynamic, 16, Balanced>(q, i);
            return std::move(q).where(std::move(test)).project(key);
        });
    };
    boolean.template operator()<true>();
    boolean.template operator()<false>();
    std::array<int, 64> ids;
    std::iota(ids.begin(), ids.end(), 1);
    auto membership = [&](int n) {
        auto q = base<Dynamic>();
        auto values = std::span(ids).first(n);
        if constexpr (Dynamic) {
            auto test = take(take(q.resolve("id")).in(values));
            return std::move(q).where(std::move(test)).project(key);
        } else return q.where(key.in(values)).project(key);
    };
    for (int width : {0, 8, 64})
        run.fixture(mode + "in" + std::to_string(width), [&](int) { return membership(width); });
    if (run.mode == "layout") return;
    if (run.mode != "memory")
        run.measure(mode + "rotate/combined", [&](int i) { return generate(membership(1 + i % 64)); });

    // Identical lengths and values per iteration, different resident data.
    for (int count : {64, 1024}) {
        auto name = mode + "rotate/prebuilt" + std::to_string(count);
        if (run.mode == "memory") memory::start();
        std::vector<decltype(membership(1))> ring;
        ring.reserve(count);
        for (int i = 0; i < count; ++i)
            ring.push_back(membership(1 + i % 64));
        if (run.mode == "memory") {
            auto resident = memory::stop();
            std::cout << name << '\t' << resident.live << '\n';
        } else {
            run.measure(name, [&](int i) { return generate(ring[i % count]); });
        }
    }
}

} // namespace

int main(int argc, char** argv) try
{
    check(argc == 3);
    experiment run{argv[1], std::ofstream(argv[2]), nullptr, {}};
    run.out.exceptions(std::ios::failbit | std::ios::badbit);
    if (run.mode == "db" || run.mode == "layout") {
        bench::database storage("memory");
        if (run.mode == "layout") {
#ifdef DB_sqlite
            std::cout << "SQLite " << sqlite3_libversion() << '\n';
#else
            check(storage.db.schema_prefix() == schema);
            std::cout << "PostgreSQL " << PQserverVersion(storage.db.handle())
                      << " libpq " << PQlibVersion() << '\n';
#endif
            auto layout = []<class T>(const char* type) {
                std::cout << type << ' ' << sizeof(T) << ' ' << alignof(T) << '\n';
            };
            layout.template operator()<refql::expression_node>("expression_node");
            layout.template operator()<refql::value_node>("value_node");
            layout.template operator()<refql::projection_term>("projection_term");
            layout.template operator()<refql::source_description>("source_description");
            layout.template operator()<refql::value_description>("value_description");
            layout.template operator()<description>("select_description");
        }
        run.db = &storage.db;
        auto tx = take(storage.db.begin_transaction());
        take(refql::create_table<render_item>(storage.db));
        take(refql::create_table<render_tag>(storage.db));
        take(storage.db.execute("INSERT INTO render_tag VALUES (1,12),(2,22)"));
        take(storage.db.execute("INSERT INTO render_item VALUES (1,4,10,2,1,2,3,4),(2,1,9,3,4,3,2,1)"));
        workloads<false>(run);
        workloads<true>(run);
        take(tx.rollback());
    } else {
        if (run.mode == "cache") check(RUNNING_ON_VALGRIND);
        workloads<false>(run);
        workloads<true>(run);
    }
    run.out.close();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
