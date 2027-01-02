#include "common/dataset.hpp"
#include "backend.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>

namespace bench {

struct m33_document
{
    [[=refql::primary_key{}]] int id;
    refql::json raw;
    refql::jsonb data;
};
constexpr auto doc_id = refql::field<^^m33_document::id>;
constexpr auto data = refql::field<^^m33_document::data>;

struct indexed_document
{
    [[=refql::primary_key{}]] int id;
    refql::jsonb data;
};
constexpr auto score = refql::schema_expr<[] {
    return refql::json_value<int>(refql::field<^^indexed_document::data>, {"score"});
}>;
consteval auto schema_of(std::type_identity<indexed_document>)
{
    return refql::schema{refql::index{"checked_score", score}};
}

void seed(db_type& db)
{
    take(refql::create_table<m33_document>(db));
#ifdef DB_sqlite
    take(db.execute(R"(WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<100000),
        docs AS (SELECT i,json_object('score',i%100,'name','part '||i,'items',json_array(1,2,3)) doc FROM seq)
        INSERT INTO m33_document SELECT i,doc,jsonb(doc) FROM docs)"));
#else
    take(db.execute(R"(INSERT INTO m33_document SELECT i,doc,doc::jsonb FROM
        (SELECT i,format('{"score":%s,"name":"part %s","items":[1,2,3]}',i%100,i)::json doc
         FROM generate_series(1,100000) i) s)"));
#endif
    take(db.execute("ANALYZE m33_document"));
#ifdef DB_sqlite
    std::string sizes = "SELECT sum(length(CAST(raw AS BLOB))),sum(length(data)) FROM m33_document";
#else
    std::string sizes = "SELECT sum(pg_column_size(raw)),sum(pg_column_size(data)) FROM m33_document";
#endif
    driver_command(db, sizes, false).execute([](auto&) {}, [](const auto& row) {
        std::cout << "total column bytes, JSON " << take(read_value<std::int64_t>(row,0))
                  << ", JSONB " << take(read_value<std::int64_t>(row,1)) << std::endl;
    });
}

// The independent SQL uses native JSON operations on the bounded fixture.
// Results are checked outside the timed interval, including every update.
template<bool Update = false>
void measure(db_type& db, std::ostream& csv, std::string_view name, std::string sql, auto typed, auto dynamic,
             auto bind, std::string checked = {})
{
    using namespace std::chrono;
    driver_command native(db, std::move(sql), true);
    std::optional<driver_command> control;
    if (!checked.empty()) control.emplace(db, std::move(checked), true);
    auto prepare = [&](const auto& query) {
        if constexpr (Update) return take(refql::prepare_update(db, query));
        else return take(refql::prepare_select(db, query));
    };
    auto t = prepare(typed);
    auto d = prepare(dynamic);
    auto baseline = [&](driver_command& command) {
        decltype(take(t.execute(typed))) rows;
        command.execute(bind, [&](const auto& row) {
            rows.push_back(take(read_value<typename decltype(rows)::value_type>(row, 0)));
        });
        return rows;
    };
    // Every measured UPDATE starts from the same physical table. Roll
    // back the temporary relfilenode too, avoiding an ever longer chain
    // of dead tuple versions inside the enclosing PostgreSQL transaction.
    auto reset = [&] {
        if constexpr (Update) {
            take(db.execute("SAVEPOINT document_sample"));
#ifndef DB_sqlite
            take(db.execute("TRUNCATE m33_document"));
            take(db.execute("INSERT INTO m33_document SELECT * FROM m33_seed"));
#endif
        }
    };
    auto restore = [&] {
        if constexpr (Update) {
            // Validate the new values as well as the returned identifiers.
            auto changed = refql::select<m33_document>().where(refql::json_value<int>(data, {"score"}) == 7);
            check(take(refql::execute(db, changed.project(doc_id))).size() == 100000);
            take(db.execute("ROLLBACK TO document_sample"));
            take(db.execute("RELEASE document_sample"));
        }
    };
    reset();
    auto expected = baseline(native);
    restore();
    if constexpr (Update) std::ranges::sort(expected);
    check(expected.size() == (name.starts_with("filter") ? 1000 : name.starts_with("sum") ? 1 : 100000));
    auto run = [&](int path) {
        reset();
        auto begin = steady_clock::now();
        auto rows = path == 0 ? baseline(native) : path == 1 ? take(t.execute(typed))
                  : path == 2 ? take(d.execute(dynamic)) : baseline(*control);
        double ms = duration<double, std::milli>(steady_clock::now() - begin).count();
        restore();
        if constexpr (Update) std::ranges::sort(rows);
        check(rows == expected);
        return ms;
    };
    constexpr int rounds = 12;
    int paths = control ? 4 : 3;
    std::string_view labels[]{"sql", "typed", "dynamic", "checked_sql"};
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

template<auto Field>
void compare_reads(db_type& db, std::ostream& csv, std::string column)
{
    using doc = typename decltype(Field)::value_type;
    auto fixed = refql::select<m33_document>();
    auto dynamic = refql::dynamic_select<m33_document>();
    auto field = take(dynamic.resolve_as<doc>(column));
    auto x = refql::json_value<int>(Field, {"score"});
    auto y = refql::json_value<int>(field, {"score"});
    auto none = [](auto&) {};
    auto key = [](auto& writer) { take(bind_value(writer, 1, std::string("score"))); };
#ifdef DB_sqlite
    auto extract = "json_extract(" + column + ",'$.'||?1)";
    auto kind = "json_type(" + column + ",'$.'||?1)";
    auto checked = "CASE WHEN " + kind + "='integer' THEN refql_i32(" + extract +
                   ") WHEN " + kind + " IS NULL OR " + kind + "='null' THEN NULL ELSE json('') END";
    auto output = column == "raw" ? column : "json(" + column + ")";
    std::string read_check = column == "raw" ?
        "SELECT CASE WHEN typeof(raw)='text' AND json_valid(raw) THEN raw ELSE json('') END FROM m33_document ORDER BY id" :
        "SELECT CASE WHEN typeof(data)='blob' AND json_valid(data,8) THEN json(data) ELSE json('') END FROM m33_document ORDER BY id";
#else
    auto extract = "(" + column + " ->> $1::text)::integer";
    auto kind = (column == "raw" ? "json_typeof(" : "jsonb_typeof(") + column + " -> $1::text)";
    auto checked = "CASE WHEN " + kind + "='number' THEN " + extract + " WHEN " + kind +
                   " IS NULL OR " + kind + "='null' THEN NULL ELSE ('bad type '||" + kind + ")::integer END";
    auto output = column;
    std::string read_check;
#endif
    measure(db, csv, "read_" + column, "SELECT " + output + " FROM m33_document ORDER BY id",
        fixed.order_by(doc_id.ascending()).project(Field),
        refql::dynamic_select<m33_document>().order_by(doc_id.ascending()).project(field), none, read_check);
    measure(db, csv, "extract_" + column, "SELECT " + extract + " FROM m33_document ORDER BY id",
        fixed.order_by(doc_id.ascending()).project(x),
        refql::dynamic_select<m33_document>().order_by(doc_id.ascending()).project(y), key,
        "SELECT " + checked + " FROM m33_document ORDER BY id");
    measure(db, csv, "sum_" + column, "SELECT sum(" + extract + ") FROM m33_document",
        fixed.project(refql::sum(x)), dynamic.project(refql::sum(y)), key);
    auto filter = refql::dynamic_select<m33_document>();
    filter.where(y == 42);
    measure(db, csv, "filter_" + column, "SELECT id FROM m33_document WHERE " + extract +
        " = " + p2 + " ORDER BY id", fixed.where(x == 42).order_by(doc_id.ascending()).project(doc_id),
        filter.order_by(doc_id.ascending()).project(doc_id), [&](auto& writer) {
            key(writer);
            take(bind_value(writer, 2, 42));
        });
}

// Keep the original integer fixture unchanged. The second fixture puts
// a boolean and a string in every document for the other scalar paths.
struct m33_properties
{
    [[=refql::primary_key{}]] int id;
    refql::json raw;
    refql::jsonb data;
};

template<auto Field>
void compare_properties(db_type& db, std::ostream& csv, std::string column)
{
    constexpr auto key = refql::field<^^m33_properties::id>;
    auto fixed = refql::select<m33_properties>().order_by(key.ascending());
    auto dyn = refql::dynamic_select<m33_properties>();
    dyn.order_by(key.ascending());
    auto field = take(dyn.resolve_as<typename decltype(Field)::value_type>(column));
    auto compare = [&]<class T>(std::string member, std::string label) {
        constexpr bool flag = std::same_as<T, bool>;
#ifdef DB_sqlite
        auto raw = "json_extract(" + column + ",'$.'||?1)";
        auto kind = "json_type(" + column + ",'$.'||?1)";
        auto checked = "CASE WHEN " + kind + (flag ? " IN ('true','false')" : "='text'") +
            " THEN " + (flag ? "refql_bool(" : "refql_text(") + raw + ") WHEN " + kind +
            " IS NULL OR " + kind + "='null' THEN NULL ELSE json('') END";
#else
        auto raw = "(" + column + " ->> $1::text)" + (flag ? "::boolean" : "");
        auto kind = (column == "raw" ? "json_typeof(" : "jsonb_typeof(") + column + " -> $1::text)";
        auto checked = "CASE WHEN " + kind + (flag ? "='boolean'" : "='string'") + " THEN " + raw +
            " WHEN " + kind + " IS NULL OR " + kind + "='null' THEN NULL ELSE ('bad type '||" + kind +
            ")::integer::text" + (flag ? "::boolean" : "") + " END";
#endif
        auto select = [](const auto& expr) { return "SELECT " + expr + " FROM m33_properties ORDER BY id"; };
        measure(db, csv, label + "_" + column, select(raw),
            fixed.project(refql::json_value<T>(Field, {member})),
            dyn.project(refql::json_value<T>(field, {member})),
            [&](auto& writer) { take(bind_value(writer, 1, member)); }, select(checked));
    };
    compare.template operator()<bool>("live", "boolean");
    compare.template operator()<std::string>("title", "string");
}

void compare(db_type& db, std::ostream& csv)
{
    compare_reads<refql::field<^^m33_document::raw>>(db, csv, "raw");
    compare_reads<data>(db, csv, "data");
    auto edit = refql::dynamic_update<m33_document>();
    auto field = take(edit.resolve_as<refql::jsonb>("data"));
#ifdef DB_sqlite
    std::string update = "UPDATE m33_document SET data=jsonb_set(data,'$.'||?1,?2) RETURNING id";
#else
    take(db.execute("CREATE TEMP TABLE m33_seed AS SELECT * FROM m33_document ORDER BY id"));
    std::string update = "UPDATE m33_document SET data=jsonb_set(data,ARRAY[$1::text],to_jsonb($2::integer)) RETURNING id";
#endif
    measure<true>(db, csv, "update_data", update,
        refql::update<m33_document>().set(data, refql::json_set(data, {"score"}, 7)).all_rows().returning(doc_id),
        edit.set(data, refql::json_set(field, {"score"}, 7)).all_rows().returning(doc_id),
        [](auto& writer) {
            take(bind_value(writer, 1, std::string("score")));
            take(bind_value(writer, 2, 7));
        });

    take(refql::create_table<indexed_document>(db));
    take(db.execute("INSERT INTO indexed_document SELECT id,data FROM m33_document"));
#ifdef DB_sqlite
    std::string native = "json_extract(data,'$.score')";
#else
    std::string native = "(data ->> 'score')::integer";
#endif
    take(db.execute("CREATE INDEX native_score ON indexed_document ((" + native + "))"));
    take(db.execute("ANALYZE indexed_document"));
    constexpr auto key = refql::field<^^indexed_document::id>;
    auto dyn = refql::dynamic_select<indexed_document>();
    dyn.where(score == 42);
    measure(db,csv,"filter_index","SELECT id FROM indexed_document WHERE " + native + "=" + p1 + " ORDER BY id",
        refql::select<indexed_document>().where(score == 42).order_by(key.ascending()).project(key),
        dyn.order_by(key.ascending()).project(key),
        [](auto& writer) { take(bind_value(writer, 1, 42)); });

    take(refql::create_table<m33_properties>(db));
    auto properties = R"(SELECT id,'{"live":'||CASE WHEN id%2=0 THEN 'true' ELSE 'false' END||
        ',"title":"item '||id||'","qty":99}' AS doc FROM m33_document)";
#ifdef DB_sqlite
    take(db.execute(std::string("INSERT INTO m33_properties SELECT id,doc,jsonb(doc) FROM (") + properties + ")"));
#else
    take(db.execute(std::string("INSERT INTO m33_properties SELECT id,doc::json,doc::jsonb FROM (") + properties + ") s"));
#endif
    take(db.execute("ANALYZE m33_properties"));
    compare_properties<refql::field<^^m33_properties::raw>>(db, csv, "raw");
    compare_properties<refql::field<^^m33_properties::data>>(db, csv, "data");
}

} // namespace bench

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ofstream csv(argv[1]);
    bench::check(csv.good());
    csv << "workload,path,round,rows,ms\n";
    std::cout << "bytes: path " << sizeof(refql::json_path) << ", scalar node " << sizeof(refql::value_node)
              << ", projection term " << sizeof(refql::projection_term) << '\n';
    bench::database storage("memory");
    auto& db = storage.db;
    auto tx = bench::take(db.begin_transaction());
    bench::seed(db);
    bench::compare(db, csv);
    bench::take(tx.rollback());
}
