#ifndef REFQL_BENCHMARK_COMPARISONS_H
#define REFQL_BENCHMARK_COMPARISONS_H

#include "dataset.hpp"
#include "backend.hpp"

namespace bench {

enum class layer { native, driver, mapping, api };

struct strategy
{
    layer level;
    bool reuse;
    std::string name;
};

inline std::string table(std::string_view name)
{
    return std::string(schema) + "refql_bench_" + std::string(name);
}

struct command
{
    std::optional<native_command> native;
    std::optional<driver_command> driver;

    command(db_type& db, const std::string& sql, const strategy& mode)
    {
        if (mode.level == layer::native)
            native.emplace(db, sql, mode.reuse);
        else if (mode.level != layer::api)
            driver.emplace(db, sql, mode.reuse);
    }
};

template<class T>
T decode_native(native_row row)
{
    if constexpr (std::same_as<T, entry>)
        return {row.integer(0), row.integer(1), row.text(2)};
    else
        return {row.integer(0), row.integer(1), row.text(2), row.text(3), row.text(4),
                row.text(5), row.text(6), row.text(7), row.text(8), row.text(9)};
}

template<class T>
T decode_driver(const auto& row)
{
    auto integer = [&](int i) { return take(read_value<int>(row, i)); };
    auto text = [&](int i) { return take(read_value<std::string>(row, i)); };
    if constexpr (std::same_as<T, entry>)
        return {integer(0), integer(1), text(2)};
    else
        return {integer(0), integer(1), text(2), text(3), text(4), text(5), text(6), text(7), text(8), text(9)};
}

// The same owning vector and input parameter on each path. The wide shape
// repeats a column under distinct names to isolate per-column decoding.
template<class T, bool ReuseLayout = false>
void scan(benchmark::State& state, db_type& db, strategy mode, int size)
{
    std::string columns = "id, team, label";
    if constexpr (std::same_as<T, wide>)
        columns += ", label AS a, label AS b, label AS c, label AS d, label AS e, label AS f, label AS g";
    command stmt(db, "SELECT " + columns + " FROM " + table("entry") + " WHERE id <= " + p1
                     + " ORDER BY id", mode);
    auto query = refql::select<entry>().where(id <= size).order_by(id.ascending());
    auto read = [&] {
        std::vector<T> rows;
        if (stmt.native) {
            stmt.native->execute({nullptr, size}, [&](native_row row) { rows.push_back(decode_native<T>(row)); });
        } else if (stmt.driver) {
            auto bind = [&](auto& writer) { take(bind_value(writer, 1, size)); };
            if constexpr (ReuseLayout) {
                refql::record_decoder<T> decoder;
                stmt.driver->execute(bind, [&](const auto& row) { rows.push_back(take(decoder.decode(row))); });
            } else {
                stmt.driver->execute(bind, [&](const auto& row) {
                    rows.push_back(mode.level == layer::mapping ? take(read_record<T>(row)) : decode_driver<T>(row));
                });
            }
        } else if constexpr (std::same_as<T, entry>) {
            rows = take(refql::execute(db, query));
        }
        return rows;
    };
    {
        auto rows = read();
        check(int(rows.size()) == size);
        for (int i = 0; i < size; ++i) {
            const auto& row = rows[i];
            check(row.id == i + 1 && row.team == i % 10 + 1 && row.label == payload);
            if constexpr (std::same_as<T, wide>)
                check(row.a == payload && row.b == payload && row.c == payload && row.d == payload
                      && row.e == payload && row.f == payload && row.g == payload);
        }
    }
    for (auto _ : state) {
        auto rows = read();
        benchmark::DoNotOptimize(rows);
    }
    state.SetItemsProcessed(state.iterations() * size);
}

// Preparation lives outside timing just like the native and driver paths.
auto prepare_if(bool enabled, auto prepare)
{
    std::optional<typename decltype(prepare())::value_type> operation;
    if (enabled)
        operation.emplace(take(prepare()));
    return operation;
}

inline void lookup(benchmark::State& state, db_type& db, strategy mode, int key)
{
    command stmt(db, "SELECT id, team, label FROM " + table("entry") + " WHERE id = " + p1, mode);
    auto prepared = prepare_if(mode.level == layer::api && mode.reuse,
                               [&] { return refql::prepare_find<entry>(db); });
    auto find = [&] {
        std::optional<entry> result;
        if (stmt.native)
            stmt.native->execute({nullptr, key}, [&](native_row row) { result = decode_native<entry>(row); });
        else if (stmt.driver)
            stmt.driver->execute([&](auto& writer) { take(bind_value(writer, 1, key)); },
                [&](const auto& row) {
                    result = mode.level == layer::mapping ? take(read_record<entry>(row)) : decode_driver<entry>(row);
                });
        else
            result = take(prepared ? prepared->execute(key) : refql::find<entry>(db, key));
        return result;
    };
    auto expected = find();
    check(key ? expected == entry{key, (key - 1) % 10 + 1, payload} : !expected);
    for (auto _ : state) {
        auto row = find();
        benchmark::DoNotOptimize(row);
    }
}

enum class change { insert, generate, update, erase };

inline void mutate(benchmark::State& state, db_type& db, strategy mode, change op, int size, bool batch)
{
    const bool generated_key = op == change::generate;
    auto target = table(generated_key ? "generated" : "write");
    std::string sql;
    switch (op) {
    case change::insert:
        sql = "INSERT INTO " + target + " (label, id) VALUES (" + p1 + ", " + p2 + ") RETURNING id";
        break;
    case change::generate:
        sql = "INSERT INTO " + target + " (label) VALUES (" + p1 + ") RETURNING id";
        break;
    case change::update:
        sql = "UPDATE " + target + " SET label = " + p1 + " WHERE id = " + p2;
        break;
    case change::erase:
        sql = "DELETE FROM " + target + " WHERE id = " + p1;
        break;
    }
    command stmt(db, sql, mode);
    const bool reuse = mode.level == layer::api && mode.reuse;
    auto insert = prepare_if(reuse && op == change::insert, [&] { return refql::prepare_insert<given>(db); });
    auto generate = prepare_if(reuse && generated_key, [&] { return refql::prepare_insert<generated>(db); });
    auto update = prepare_if(reuse && op == change::update, [&] { return refql::prepare_update<given>(db); });
    auto erase = prepare_if(reuse && op == change::erase, [&] { return refql::prepare_erase<given>(db); });
    std::vector<given> data;
    data.reserve(size);
    for (int i = 1; i <= size; ++i)
        data.push_back({payload, i});
    generated object{0, payload};
    auto apply = [&](const given& value) {
        std::int64_t key = 0;
        if (stmt.native) {
            parameters args{op == change::erase ? nullptr : &value.label, value.id, !generated_key};
            stmt.native->execute(args, [&](native_row row) { key = generated_key ? row.key() : row.integer(0); });
        } else if (stmt.driver) {
            stmt.driver->execute([&](auto& writer) {
                if (mode.level == layer::mapping) {
                    take(bind_record(writer, value));
                } else {
                    int slot = 1;
                    if (op != change::erase)
                        take(bind_value(writer, slot++, value.label));
                    if (!generated_key)
                        take(bind_value(writer, slot, value.id));
                }
            }, [&](const auto& row) {
                key = generated_key ? take(read_value<std::int64_t>(row, 0)) : take(read_value<int>(row, 0));
            });
        } else {
            switch (op) {
            case change::insert:
                key = take(insert ? insert->execute(value) : refql::insert(db, value));
                break;
            case change::generate:
                key = take(generate ? generate->execute(object) : refql::insert(db, object));
                break;
            case change::update:
                check(take(update ? update->execute(value) : refql::update(db, value)) == 1);
                break;
            case change::erase:
                check(take(erase ? erase->execute(value.id) : refql::erase<given>(db, value.id)) == 1);
                break;
            }
        }
        if (op == change::insert)
            check(key == value.id);
        if (generated_key)
            check(key > 0);
    };

    for (auto _ : state) {
        state.PauseTiming();
        if (op == change::update || op == change::erase)
            take(db.execute("INSERT INTO " + target + " SELECT 'old', id FROM " + table("entry")
                            + " WHERE id <= " + std::to_string(size)));
        state.ResumeTiming();
        if (batch) {
            auto tx = take(db.begin_transaction());
            for (const auto& value : data)
                apply(value);
            take(tx.commit());
        } else {
            for (const auto& value : data)
                apply(value);
        }
        state.PauseTiming();
        if (generated_key) {
            auto rows = take(refql::list<generated>(db));
            check(int(rows.size()) == size);
            for (const auto& row : rows)
                check(row.id > 0 && row.label == payload);
        } else {
            auto rows = take(refql::list<given>(db));
            check(op == change::erase ? rows.empty() : int(rows.size()) == size);
            for (const auto& row : rows)
                check(row.id > 0 && row.id <= size && row.label == payload);
        }
        take(db.execute("DELETE FROM " + target));
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * size);
}

// A generated key and 32 bound columns exercise the automatic parameter budget.
struct refql_bench_wide
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
    int a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p;
    int q, r, s, t, u, v, w, x, y, z, aa, ab, ac, ad, ae;
};

template<class T>
void bulk(benchmark::State& state, db_type& db, int size, bool reuse, const std::string& text, auto... options)
{
    auto handle = prepare_if(reuse, [&] { return refql::prepare_insert_many<T>(db, size, options...); });
    std::vector<T> data(size);
    for (int i = 0; i < size; ++i) {
        data[i].label = text;
        data[i].id = std::same_as<T, given> ? i + 1 : -1;
        if constexpr (std::same_as<T, refql_bench_wide>)
            data[i].ae = 42;
    }
    const auto target = table(std::same_as<T, given> ? "write" :
                              std::same_as<T, generated> ? "generated" : "wide");
    for (auto _ : state) {
        {
            auto tx = take(db.begin_transaction());
            auto result = take(handle ? handle->execute(data) : refql::insert_many(db, data, options...));
            if constexpr (std::same_as<decltype(result), std::int64_t>) {
                check(result == size);
            } else {
                check(int(result.size()) == size);
                for (int i = 0; i < size; ++i) {
                    if constexpr (std::same_as<T, given>)
                        check(result[i] == data[i].id);
                    else
                        check(result[i] > 0);
                }
            }
            take(tx.commit());
        }
        state.PauseTiming();
        auto rows = take(refql::list<T>(db));
        check(int(rows.size()) == size);
        for (const auto& row : rows) {
            check(row.id > 0 && row.label == text);
            if constexpr (std::same_as<T, given>)
                check(row.id <= size);
            if constexpr (std::same_as<T, refql_bench_wide>)
                check(row.a == 0 && row.ae == 42);
        }
        take(db.execute("DELETE FROM " + target));
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations() * size);
}

inline void comparisons(db_type& db)
{
    using benchmark::RegisterBenchmark;
    auto add = [&](strategy mode) {
        auto name = mode.name;
        if (mode.level != layer::api || !mode.reuse) {
            for (int n : {100, 1000, cardinality})
                RegisterBenchmark("scan/" + name + "/" + std::to_string(n), scan<entry>, std::ref(db), mode, n)
                    ->UseRealTime();
        }
        if (mode.level != layer::api)
            RegisterBenchmark("wide/" + name, scan<wide>, std::ref(db), mode, 1000)->UseRealTime();
        for (int key : {0, 50000})
            RegisterBenchmark((key ? "hit/" : "miss/") + name, lookup, std::ref(db), mode, key)->UseRealTime();

        auto write = [&](const char* title, change op, int n, bool batch = true) {
            auto label = std::string(title) + "/" + name + "/" + std::to_string(n);
            RegisterBenchmark(label, mutate, std::ref(db), mode, op, n, batch)
                ->UseRealTime()->Iterations(n == 1 ? 20 : n == 100 ? 3 : 1);
        };
        for (int n : {1, 100, 1000, 10000})
            write("insert", change::insert, n);
        write("autocommit", change::insert, 20, false);
        if (mode.level != layer::mapping) {
            write("generated", change::generate, 100);
            for (int n : {1, 100}) {
                write("update", change::update, n);
                write("erase", change::erase, n);
            }
        }
    };
    for (bool reuse : {false, true}) {
        std::string suffix = reuse ? "/reuse" : "/once";
        add({layer::native, reuse, "native" + suffix});
        add({layer::driver, reuse, "driver" + suffix});
        add({layer::mapping, reuse, "mapping" + suffix});
    }
    add({layer::api, false, "api/once"});
    add({layer::api, true, "api/reuse"});
    for (int n : {100, 1000, 10000}) {
        auto add_bulk = [&]<class T>(std::string prefix, bool reuse, auto... options) {
            RegisterBenchmark(prefix + std::to_string(n), [&db, n, reuse, options...](benchmark::State& state) {
                bulk<T>(state, db, n, reuse, payload, options...);
            })->UseRealTime()->Iterations(n == 100 ? 3 : 1);
        };
        add_bulk.operator()<given>("bulk/once/", false);
        add_bulk.operator()<given>("bulk/reuse/", true);
        add_bulk.operator()<given>("bulk/count/", false, refql::without_keys);
        add_bulk.operator()<generated>("bulk/generated/once/", false);
        add_bulk.operator()<generated>("bulk/generated/count/", false, refql::without_keys);
    }
    strategy mapped{layer::mapping, true, "decoder/reuse"};
    for (int n : {100, 1000, cardinality})
        RegisterBenchmark("scan/decoder/reuse/" + std::to_string(n), scan<entry, true>, std::ref(db), mapped, n)
            ->UseRealTime();
    RegisterBenchmark("wide/decoder/reuse", scan<wide, true>, std::ref(db), mapped, 1000)->UseRealTime();
}

} // namespace bench

#endif // REFQL_BENCHMARK_COMPARISONS_H
