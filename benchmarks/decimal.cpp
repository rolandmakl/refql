#include "common/dataset.hpp"
#include "backend.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>

namespace bench {

using euro = refql::money<struct EUR, 2>;
using rate = refql::decimal<4>;
using refql::rounding;
struct m32_invoice
{
    [[=refql::primary_key{}]] int id;
    [[=refql::indexed{}]] euro net;
    rate tax;
    euro fee;
};

constexpr auto invoice_id = refql::field<^^m32_invoice::id>;
constexpr auto net = refql::field<^^m32_invoice::net>;
constexpr auto tax = refql::field<^^m32_invoice::tax>;
constexpr auto fee = refql::field<^^m32_invoice::fee>;

void seed(db_type& db)
{
    take(refql::create_table<m32_invoice>(db));
#ifdef DB_sqlite
    take(db.execute(R"(WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<100000)
        INSERT INTO m32_invoice SELECT i,i-50000,500+i%2201,0 FROM seq)"));
#else
    take(db.execute(R"(INSERT INTO m32_invoice SELECT i,i-50000,500+i%2201,0 FROM generate_series(1,100000) i)"));
    take(db.execute("CREATE TABLE native_invoice (id integer PRIMARY KEY, net numeric(19,2) NOT NULL, "
                    "tax bigint NOT NULL, fee bigint NOT NULL)"));
    take(db.execute("CREATE INDEX native_range ON native_invoice(net)"));
    take(db.execute("INSERT INTO native_invoice SELECT id, net*0.01, tax, fee FROM m32_invoice ORDER BY id"));
    take(db.execute("ANALYZE native_invoice"));
#endif
    take(db.execute("ANALYZE m32_invoice"));
}

// The independent SQL uses integer arithmetic on the bounded fixture.
// Results are checked outside the timed interval, including every update.
template<bool Update = false>
void measure(db_type& db, std::ostream& csv, std::string_view name, std::string sql, auto typed, auto dynamic,
             auto bind, std::string alternative = {})
{
    using namespace std::chrono;
    driver_command native(db, std::move(sql), true);
    std::optional<driver_command> extra;
    if (!alternative.empty()) extra.emplace(db, std::move(alternative), true);
    auto prepare = [&](const auto& query) {
        if constexpr (Update) return take(refql::prepare_update(db, query));
        else return take(refql::prepare_select(db, query));
    };
    auto t = prepare(typed);
    auto d = prepare(dynamic);
    auto baseline = [&](driver_command& command) {
        decltype(take(t.execute(typed))) rows;
        command.execute(bind, [&](const auto& row) {
            rows.push_back(euro::from_raw(take(read_value<std::int64_t>(row, 0))));
        });
        return rows;
    };
    // Every measured UPDATE starts from the same physical table. Roll
    // back the temporary relfilenode too, avoiding an ever longer chain
    // of dead tuple versions inside the enclosing PostgreSQL transaction.
    auto reset = [&] {
        if constexpr (Update) {
            take(db.execute("SAVEPOINT invoice_sample"));
#ifndef DB_sqlite
            take(db.execute("TRUNCATE m32_invoice"));
            take(db.execute("INSERT INTO m32_invoice SELECT * FROM m32_seed"));
#endif
        }
    };
    auto restore = [&] {
        if constexpr (Update) {
            take(db.execute("ROLLBACK TO invoice_sample"));
            take(db.execute("RELEASE invoice_sample"));
        }
    };
    reset();
    auto expected = baseline(native);
    restore();
    if constexpr (Update) std::ranges::sort(expected);
    check(expected.size() == (name == "indexed" ? 1000 : name == "sum" || name == "mean" ? 1 : 100000));
    auto run = [&](int path) {
        reset();
        auto begin = steady_clock::now();
        auto rows = path == 0 ? baseline(native) : path == 1 ? take(t.execute(typed))
                  : path == 2 ? take(d.execute(dynamic)) : baseline(*extra);
        double ms = duration<double, std::milli>(steady_clock::now() - begin).count();
        restore();
        if constexpr (Update) std::ranges::sort(rows);
        check(rows == expected);
        return ms;
    };
    constexpr int rounds = 12;
    int paths = extra ? 4 : 3;
    std::string_view labels[]{"sql", "typed", "dynamic", name == "tax" ? "checked_sql" : "native_numeric"};
    std::array<std::array<double, rounds>, 4> samples{};
    for (int i = 0; i < paths; ++i) run(i);
    for (int r = 0; r < rounds; ++r) {
        for (int k = 0; k < paths; ++k) {
            int path = (k + r) % paths;
            double ms = run(path);
            csv << name << ',' << labels[path] << ',' << r << ',' << expected.size() << ',' << ms << '\n';
            samples[path][r] = ms;
        }
    }
    for (int i = 0; i < paths; ++i) {
        std::ranges::sort(samples[i]);
        std::cout << name << '/' << labels[i] << " median ms " << (samples[i][rounds/2-1] + samples[i][rounds/2]) / 2 << std::endl;
    }
}

void compare(db_type& db, std::ostream& csv)
{
    auto fixed = refql::select<m32_invoice>();
    auto dynamic = refql::dynamic_select<m32_invoice>();
    auto price = take(dynamic.resolve_as<euro>("net"));
    auto ratio = take(dynamic.resolve_as<rate>("tax"));
    auto none = [](auto&) {};
    measure(db, csv, "read", "SELECT net FROM m32_invoice ORDER BY id",
        fixed.order_by(invoice_id.ascending()).project(net),
        refql::dynamic_select<m32_invoice>().order_by(invoice_id.ascending()).project(price), none);
    auto threshold = euro::from_raw(49001);
    auto filtered = refql::dynamic_select<m32_invoice>();
    // Resolve a runtime field predicate with the normal bound operand path.
    auto field = take(filtered.resolve("net"));
    filtered.where(take(field.greater_equal(threshold)));
    measure(db, csv, "indexed", std::string("SELECT net FROM m32_invoice WHERE net >= ") + p1 + " ORDER BY net",
        fixed.where(net >= threshold).order_by(net.ascending()).project(net),
        filtered.order_by(net.ascending()).project(price),
        [&](auto& writer) { take(bind_value(writer, 1, threshold.raw())); });
    auto amount = [](auto a, auto b) { return refql::multiply<2>(a, b, rounding::half_away_from_zero); };
    std::string checked;
#ifdef DB_sqlite
    // Isolate the checked callback cost from the additional scalar guards
    // in the generated statement. The callback validates both arguments.
    checked = "SELECT refql_decimal(" + std::to_string(int(refql::detail::decimal_op::multiply))
            + ",2,4,2," + std::to_string(int(rounding::half_away_from_zero)) + ",net,tax) FROM m32_invoice ORDER BY id";
#else
    checked = "SELECT round((CASE WHEN pg_typeof(net) = 'bigint'::regtype THEN net "
              "ELSE ('bad amount ' || pg_typeof(net)::text)::bigint END)::numeric * "
              "(CASE WHEN pg_typeof(tax) = 'bigint'::regtype THEN tax "
              "ELSE ('bad rate ' || pg_typeof(tax)::text)::bigint END)::numeric * 0.0001)::bigint "
              "FROM m32_invoice ORDER BY id";
#endif
    measure(db, csv, "tax",
#ifdef DB_sqlite
        "SELECT (net*tax + CASE WHEN net<0 THEN -5000 ELSE 5000 END)/10000 FROM m32_invoice ORDER BY id",
#else
        "SELECT round(net::numeric * tax * 0.0001)::bigint FROM m32_invoice ORDER BY id",
#endif
        fixed.order_by(invoice_id.ascending()).project(amount(net, tax)),
        refql::dynamic_select<m32_invoice>().order_by(invoice_id.ascending()).project(amount(price, ratio)), none, checked);
    std::string numeric;
#ifndef DB_sqlite
    numeric = "SELECT (sum(net)*100)::bigint FROM native_invoice";
#endif
    measure(db, csv, "sum", "SELECT CAST(sum(net) AS BIGINT) FROM m32_invoice",
        fixed.project(refql::sum(net)), dynamic.project(refql::sum(price)), none, numeric);
    auto mean = [](auto a) { return refql::avg<2>(a, rounding::half_even); };
    measure(db, csv, "mean",
        "SELECT CAST(sum(net) AS BIGINT)/count(net) + CASE WHEN abs(CAST(sum(net) AS BIGINT)%count(net))*2>count(net) OR "
        "(abs(CAST(sum(net) AS BIGINT)%count(net))*2=count(net) AND abs((CAST(sum(net) AS BIGINT)/count(net))%2)=1) "
        "THEN CASE WHEN sum(net)<0 THEN -1 ELSE 1 END ELSE 0 END FROM m32_invoice",
        fixed.project(mean(net)), dynamic.project(mean(price)), none);
    auto w = refql::window().order_by(invoice_id.ascending());
    measure(db, csv, "running",
#ifdef DB_sqlite
        "SELECT sum(net) OVER (ORDER BY id) FROM m32_invoice ORDER BY id",
#else
        "SELECT (sum(net) OVER (ORDER BY id))::bigint FROM m32_invoice ORDER BY id",
#endif
        fixed.order_by(invoice_id.ascending()).project(refql::sum(net).over(w)),
        refql::dynamic_select<m32_invoice>().order_by(invoice_id.ascending()).project(refql::sum(price).over(w)), none);
#ifndef DB_sqlite
    take(db.execute("CREATE TEMP TABLE m32_seed AS SELECT * FROM m32_invoice ORDER BY id"));
#endif
    auto edit = refql::dynamic_update<m32_invoice>();
    auto input = take(edit.resolve_as<euro>("net"));
    measure<true>(db, csv, "update", "UPDATE m32_invoice SET fee=net+net RETURNING fee",
        refql::update<m32_invoice>().set(fee, net + net).all_rows().returning(fee),
        edit.set(fee, input + input).all_rows().returning(fee), none);
}

} // namespace bench

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ofstream csv(argv[1]);
    bench::check(csv.good());
    csv << "workload,path,round,rows,ms\n";
    std::cout << "bytes: amount " << sizeof(bench::euro) << ", scalar node " << sizeof(refql::value_node)
              << ", projection term " << sizeof(refql::projection_term) << '\n';
    bench::database storage("memory");
    auto& db = storage.db;
    auto tx = bench::take(db.begin_transaction());
    bench::seed(db);
    bench::compare(db, csv);
    bench::take(tx.rollback());
}
