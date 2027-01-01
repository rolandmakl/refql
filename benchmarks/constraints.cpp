#include "common/dataset.hpp"
#include "backend.hpp"

#include <chrono>
#include <fstream>
#include <map>

namespace bench {

struct m30_product
{
    int id;
    std::string sku;
    std::optional<int> deleted;
};

constexpr auto product_id = refql::field<^^m30_product::id>;
constexpr auto sku = refql::field<^^m30_product::sku>;
constexpr auto deleted = refql::field<^^m30_product::deleted>;
constexpr auto active = refql::schema_expr<[] { return deleted.is_null(); }>;
constexpr auto normalized = refql::schema_expr<[] { return refql::lower(sku); }>;

consteval auto schema_of(std::type_identity<m30_product>)
{
    return refql::schema{
        refql::check{"positive", product_id > 0},
        refql::index{"m30_lookup", normalized}.where(active)
    };
}

auto typed(const std::string& value)
{
    return refql::select<m30_product>().where(active && normalized == value).project(product_id);
}

auto dynamic(const std::string& value)
{
    auto q = refql::dynamic_select<m30_product>();
    q.where(active).where(normalized == value);
    return q.project(product_id);
}

auto checked(const std::string& value)
{
    return refql::select<m30_product>().where(deleted.is_null()).where(refql::lower(sku) == value).project(product_id);
}

std::string plan(db_type& db, const auto& query)
{
#ifdef DB_sqlite
    std::string text;
    for (auto& step : take(refql::sqlite::explain_query_plan(db, query))) text += step.detail + "\n";
    return text;
#else
    return take(refql::postgres::explain(db, query));
#endif
}

std::string lookup_sql()
{
    return std::string("SELECT id FROM ") + schema + "m30_product WHERE deleted IS NULL AND lower(sku)=" + p1;
}

std::string sql_plan(db_type& db)
{
#ifdef DB_sqlite
    auto stmt = take(db.prepare("EXPLAIN QUERY PLAN " + lookup_sql()));
    take(bind_value(stmt, 1, std::string("sku10")));
    std::string result;
    while (auto row = take(stmt.step())) result += take(read_value<std::string>(*row, 3)) + "\n";
    return result;
#else
    refql::postgres::parameter_list params;
    take(bind_value(params, 1, std::string("sku10")));
    return take(refql::postgres::explain(db, lookup_sql(), {}, params));
#endif
}

std::int64_t index_bytes(db_type& db)
{
#ifdef DB_sqlite
    if (!sqlite3_compileoption_used("ENABLE_DBSTAT_VTAB")) return -1;
    auto stmt = take(db.prepare("SELECT sum(pgsize) FROM dbstat WHERE name='m30_lookup'"));
    return take(read_value<std::int64_t>(*take(stmt.step()), 0));
#else
    auto rows = take(db.execute("SELECT pg_relation_size('public.m30_lookup')"));
    return take(read_value<std::int64_t>(take(rows.row(0)), 0));
#endif
}

double elapsed(auto run)
{
    auto start = std::chrono::steady_clock::now();
    run();
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
}

struct trial
{
    db_type& db;
    std::ostream& csv;
    std::ostream& plans;
    std::map<std::string, std::vector<double>> samples;

    void run(int round, int scenario)
    {
        auto tx = take(db.begin_transaction());
        const char* names[]{"plain", "check", "full", "partial"};
        auto record = [&](std::string name, double value) {
            name = names[scenario] + std::string("/") + name;
            samples[name].push_back(value);
            csv << round << ',' << name << ',' << value << '\n';
        };
        if (scenario == 3) {
            take(refql::create_table<m30_product>(db));
        } else {
            auto ddl = std::string("CREATE TABLE m30_product(id INTEGER NOT NULL, sku TEXT NOT NULL, deleted INTEGER");
            if (scenario) ddl += ", CONSTRAINT positive CHECK(id>0)";
            take(db.execute(ddl + ")"));
            if (scenario == 2) take(db.execute("CREATE INDEX m30_lookup ON m30_product(lower(sku))"));
        }
        record("insert_us", elapsed([&] {
            take(db.execute(
#ifdef DB_sqlite
                "WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<100000) "
#else
                "WITH seq(i) AS (SELECT generate_series(1,100000)) "
#endif
                "INSERT INTO m30_product SELECT i,'SKU' || i,CASE WHEN i%10=0 THEN NULL ELSE 1 END FROM seq"));
        }));
        take(db.execute("ANALYZE m30_product"));
        if (scenario >= 2) record("index_bytes", double(index_bytes(db)));
        if (scenario && !round) {
            plans << names[scenario] << " SQL\n" << sql_plan(db) << "\ntyped\n" << plan(db, typed("sku10")) << "\ndynamic\n"
                  << plan(db, dynamic("sku10")) << "\nchecked\n" << plan(db, checked("sku10")) << '\n';
        }

        // Every path binds one string, reads an integer and owns its vector.
        // Rotate the order to share cache warmup. Use the same keys per path.
        auto time = [&](std::string label, int count, auto read) {
            auto lookup = [&](int i) {
                int id = ((i * 1777 + round * 137) % 10000 + 1) * 10;
                auto result = read("sku" + std::to_string(id));
                check(result.size() == 1 && result.front() == id);
            };
            lookup(0);
            record(label, elapsed([&] { for (int i = 1; i <= count; ++i) lookup(i); }) / count);
        };
        if (scenario) {
            int count = scenario == 1 ? 8 : 512;
            for (int k = 0; k < 4; ++k) {
                switch ((round + k) % 4) {
                case 0: {
                    driver_command cmd(db, lookup_sql(), true);
                    time("sql_us", count, [&](auto value) {
                        std::vector<int> result;
                        cmd.execute([&](auto& writer) { take(bind_value(writer, 1, value)); },
                                    [&](auto row) { result.push_back(take(read_value<int>(row, 0))); });
                        return result;
                    });
                    break;
                }
                case 1: {
                    auto cmd = take(refql::prepare_select(db, typed("sku10")));
                    time("typed_us", count, [&](auto value) { return take(cmd.execute(typed(value))); });
                    break;
                }
                case 2: {
                    auto cmd = take(refql::prepare_select(db, dynamic("sku10")));
                    time("dynamic_us", count, [&](auto value) { return take(cmd.execute(dynamic(value))); });
                    break;
                }
                case 3: {
                    auto cmd = take(refql::prepare_select(db, checked("sku10")));
                    // SQLite's checked lower() scans even with an expression index.
                    time("checked_us", p1[0] == '?' ? 8 : count, [&](auto value) { return take(cmd.execute(checked(value))); });
                    break;
                }
                }
            }
        }
        record("update_us", elapsed([&] { take(db.execute("UPDATE m30_product SET sku=sku || 'X'")); }));
        take(tx.rollback());
    }
};

} // namespace bench

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    std::ofstream csv(argv[1]), plans(argv[2]);
    bench::check(csv && plans);
    csv << "round,operation,value\n";
    bench::database storage("memory");
    bench::trial t{storage.db, csv, plans, {}};
    for (int round = 0; round < 7; ++round)
        for (int i = 0; i < 4; ++i) t.run(round, (i + round) % 4);
    for (auto& [name, values] : t.samples) {
        std::ranges::sort(values);
        std::cout << name << " median " << values[values.size()/2] << '\n';
    }
}
