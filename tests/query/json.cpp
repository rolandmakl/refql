#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/pmr.hpp>
#include <refql/relationships.hpp>
#include <limits>

namespace {
using test::require;
using refql::json_kind;
using refql::json_value;

struct product
{
    [[=refql::primary_key{}]] int id;
    refql::jsonb data;
    std::optional<refql::json> raw;
};

constexpr auto id = refql::field<^^product::id>;
constexpr auto data = refql::field<^^product::data>;
constexpr auto raw = refql::field<^^product::raw>;
constexpr auto memory = refql::json_path{"hardware","memory"};
constexpr auto sample = R"({ "hardware":{"memory":32}, "tags":["a","b"],"available":true,"x":null,"0":4 })";

template<class D, class T> concept readable = requires(D d) { json_value<T>(d, memory); };
template<class D> concept comparable = requires(D d) { d == d; };
static_assert(!comparable<decltype(data)> && !comparable<decltype(raw)>);
static_assert(!readable<decltype(id), int> && !readable<decltype(data), product>);
static_assert(refql::json_path{"a", 0}.valid() && !refql::json_path{-1}.valid());
static_assert(!refql::json_path{"a\"b"}.valid() && !refql::json_path{"a\0b"}.valid());

struct inventory
{
    [[=refql::primary_key{}]] int id;
    refql::jsonb data;
    [[=refql::generated_column{refql::schema_expr<[] {
        return json_value<int>(refql::field<^^inventory::data>, memory);
    }>}]] std::optional<int> ram;
};
constexpr auto ram_key = refql::schema_expr<[] {
    return json_value<int>(refql::field<^^inventory::data>, memory);
}>;
consteval auto schema_of(std::type_identity<inventory>)
{
    return refql::schema{
        refql::check{"has_hardware",refql::schema_expr<[] {
            return refql::json_exists(refql::field<^^inventory::data>, {"hardware"});
        }>},
        refql::index{"ram_key",ram_key},
        refql::index{"tag_key",refql::schema_expr<[] {
            return json_value<std::string>(refql::field<^^inventory::data>,{"tags",0});
        }>},
        refql::index{"active_key",refql::schema_expr<[] {
            return json_value<bool>(refql::field<^^inventory::data>,{"available"});
        }>}};
}

void schema(auto& db)
{
    require(refql::create_table<inventory>(db));
    auto report = require(refql::validate_table<inventory>(db));
    for (auto& i : report.issues)
        std::cerr << int(i.kind) << ' ' << i.column << " expected " << i.expected << " got " << i.actual << '\n';
    CHECK(report.valid());
    require(refql::insert(db, inventory{1,refql::jsonb{sample},{}}));
    CHECK(require(refql::one(db,refql::select<inventory>().where(ram_key == 32)))->ram == 32);
}

void storage(auto& db)
{
    require(refql::create_table<product>(db));
    CHECK(require(refql::validate_table<product>(db)).valid());
    require(refql::insert(db, product{1,refql::jsonb{sample},refql::json{sample}}));
    require(refql::insert(db, product{2,refql::jsonb{"{}"},{}}));
    auto item = require(refql::find<product>(db, 1)).value();
    CHECK(item.raw->text() == sample && item.data.text().find("memory") != std::string_view::npos);
    auto q = refql::select<product>().where(id == 1);
    auto copy = refql::insert_select<product>(q.project(id + 10, data, raw)).returning(data);
    CHECK(require(refql::execute(db,copy)).front() == item.data);
    require(db.execute("DELETE FROM product WHERE id=11"));
    auto [ram, tag, live, count, absent, present, key] = require(refql::one(db, q.project(
        json_value<int>(data,memory), json_value<std::string>(data,{"tags",1}),
        json_value<bool>(data,{"available"}), refql::json_array_length(data,{"tags"}),
        refql::json_type(data,{"absent"}), refql::json_is_null(data,{"x"}), json_value<int>(raw,{"0"})))).value();
    CHECK(ram == 32 && tag == "b" && live == true && count == 2 && absent == json_kind::missing && present && key == 4);
    auto nullable = refql::select<product>().where(id == 2).project(refql::json_type(raw,{"x"}));
    CHECK(!require(refql::execute(db, nullable)).front());
    auto dyn = refql::dynamic_select<product>();
    auto doc = require(dyn.resolve_as<refql::jsonb>("data"));
    dyn.where(refql::json_exists(doc,memory));
    dyn.where(json_value<int>(doc,memory) > 10);
    auto choice = require(dyn.resolve("data"));
    auto runtime = require(choice.json_value(memory, refql::aggregate_input::i32));
    CHECK(!runtime.template as<double>());
    CHECK(!require(dyn.resolve("id")).template json_value<int>(memory));
    CHECK(!choice.template json_value<int>({-1}));
    auto projected = dyn.project(require(runtime.template as<int>()));
    CHECK(require(refql::one(db, projected)).value() == 32);
    auto out = dyn.project(refql::json_at(doc,{"x"}));
    CHECK(require(refql::one(db, out)).value()->text() == "null");
    std::pmr::monotonic_buffer_resource arena;
    auto rows = require(refql::execute(db, q, refql::pmr::memory_resource{arena}));
    CHECK(rows.front().raw->get_allocator().resource() == &arena);
    CHECK(rows.front().data.get_allocator().resource() == &arena);
    auto runtime_fields = q.dynamic();
    auto fields = require(runtime_fields.project(require(runtime_fields.resolve("data"))));
    auto slot = require(fields.projection.locate(data));
    auto cells = require(refql::execute(db,fields,refql::pmr::memory_resource{arena}));
    CHECK(require(cells.front().get_ref(slot)).get().get_allocator().resource() == &arena);
    auto stmt = require(refql::prepare_select(db,q));
    auto cursor = require(stmt.stream(q,refql::pmr::memory_resource{arena}));
    CHECK(require(cursor.next())->data.get_allocator().resource() == &arena);
    CHECK(!require(cursor.next()));
    int seen = 0;
    require(refql::for_each_view(db, q, [&](const auto& view) {
        ++seen;
        CHECK(refql::own(view).data == item.data);
        CHECK(refql::pmr::materialize(view, arena).raw->text() == sample);
    }));
    CHECK(seen == 1);
}

struct details
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^product::id}]] int owner;
    refql::jsonb properties;
};

void relationships(auto& db)
{
    require(refql::create_table<details>(db));
    require(refql::insert(db,details{1,1,refql::jsonb{sample}}));
    constexpr auto children = refql::to_many(refql::relationship_of<^^details::owner>);
    constexpr auto doc = refql::field<^^details::properties>;
    auto filter = children.where(json_value<int>(doc,memory) == 32);
    auto fixed = refql::select<product>().where_has(filter).project(id);
    CHECK(require(refql::execute(db,fixed)) == std::vector<int>{1});
    auto dyn = refql::dynamic_select<product>();
    dyn.where_has(filter);
    CHECK(require(refql::execute(db,dyn.project(id))) == std::vector<int>{1});
}

void expressions(auto& db)
{
    auto fixed = refql::select<product>().where(id == 1);
    auto make = [&](refql::json_path path) { return fixed.project(json_value<int>(data, path)); };
    auto prepared = require(refql::prepare_select(db, make({"0"})));
    CHECK(require(prepared.execute(make({"0"}))).front() == 4);
    CHECK(!require(prepared.execute(make({"x"}))).front());
    CHECK(!prepared.execute(make({0})));
    CHECK(!prepared.execute(make(memory)));
    std::string hostile = "a.b[0]');DELETE FROM product;--";
    auto key = refql::json_path{hostile};
    hostile.clear();
    auto expr = json_value<int>(refql::json_set(data,key,42),key);
    CHECK(require(refql::one(db, fixed.project(expr))).value() == 42);
    auto [a,b,c,d,e,f,g] = require(refql::one(db, fixed.project(
        refql::json_type(data,{"x"}), refql::json_type(data,{"available"}),
        refql::json_exists(data,{"x"}), refql::json_is_null(data,{"none"}),
        refql::json_at(data,{"none"}), refql::json_exists(data,{"tags","0"}),
        refql::json_type(data)))).value();
    CHECK(a == json_kind::null && b == json_kind::boolean && c && !d && !e && !f && g == json_kind::object);
    auto [numeric, null_value, absent, array_index, string_index] = require(refql::one(db,fixed.project(
        json_value<double>(data,memory), json_value<int>(data,{"x"}), json_value<int>(data,{"absent"}),
        refql::json_exists(data,{"hardware","memory",0}), refql::json_exists(data,{0})))).value();
    CHECK(numeric == 32.0 && !null_value && !absent && !array_index && !string_index);
    auto converted = refql::to_json(refql::to_jsonb(raw));
    CHECK(require(refql::one(db, fixed.project(json_value<int>(converted,memory)))).value() == 32);
    constexpr auto source = refql::cte<product>;
    auto cte = refql::with(source.as(fixed), refql::select(source).project(
        json_value<int>(source.column<^^product::data>(),memory)));
    CHECK(require(refql::execute(db, cte)).front() == 32);
    auto value = json_value<int>(data, memory);
    auto by_type = refql::select<product>().where(refql::json_type(data, memory) == json_kind::number);
    CHECK(require(refql::execute(db,by_type.project(id))) == std::vector<int>{1});
    auto grouped = refql::select<product>().group_by(id).having(refql::sum(value) > std::int64_t{30})
        .project(id, refql::sum(value));
    CHECK(require(refql::execute(db,grouped)).size() == 1);
    auto w = refql::window().order_by(id.ascending());
    auto totals = refql::select<product>().order_by(id.ascending()).project(refql::sum(value).over(w));
    auto rows = require(refql::execute(db, totals));
    CHECK(rows.size() == 2 && rows[0] == 32 && rows[1] == 32);
}

void scalar_checks(auto& db, auto& tx)
{
    auto mark = require(tx.make_savepoint());
    constexpr auto values = R"({
        "number":42, "lo":-2147483648, "hi":2147483647, "overflow":2147483648,
        "zero":0, "one":1, "decimal":1.5, "real":1.0, "negative":-1, "exp":1e2,
        "yes":true, "no":false, "empty":null, "quoted":"42", "literal":"null",
        "flag":"true", "object":{"secret":"redact"}, "array":["redact"],
        "word":"redact", "unicode":"a\u03b2", "list":[42,false,null]})";
    require(refql::insert(db, product{3,refql::jsonb{values},refql::json{values}}));
    require(refql::insert(db, product{4,refql::jsonb{" false "},refql::json{" false "}}));
    require(refql::insert(db, product{5,refql::jsonb{" null "},refql::json{" null "}}));

    auto q = refql::select<product>().where(id == 3);
    auto rejected = [&](auto expression, bool range = false) {
        auto save = require(tx.make_savepoint());
        auto r = refql::execute(db, q.project(expression));
        CHECK(!r);
        CHECK(r.error().message.find("redact") == std::string::npos);
#ifdef DB_sqlite
        CHECK(r.error().code == (range ? SQLITE_MISMATCH : SQLITE_ERROR));
#else
        CHECK(r.error().sqlstate == (range ? "22003" : "22P02"));
#endif
        require(save.rollback());
        require(save.commit());
    };
    auto check = [&](auto doc) {
        auto number = [&](std::string key) { return json_value<int>(doc, {key}); };
        auto make = [&](std::string key) { return q.project(number(key)); };
        auto plan = require(refql::prepare_select(db, make("number")));
        CHECK(require(plan.execute(make("lo"))).front() == std::numeric_limits<int>::min());
        CHECK(require(plan.execute(make("hi"))).front() == std::numeric_limits<int>::max());
        CHECK(!require(plan.execute(make("empty"))).front());
        CHECK(!require(plan.execute(make("absent"))).front());
        auto [yes, no, missing, empty, word, n, flag] = require(refql::one(db, q.project(
            json_value<bool>(doc,{"yes"}), json_value<bool>(doc,{"no"}),
            json_value<bool>(doc,{"absent"}), json_value<std::string>(doc,{"empty"}),
            json_value<std::string>(doc,{"unicode"}), json_value<int>(doc,{"list",0}),
            json_value<bool>(doc,{"list",1})))).value();
        CHECK(yes == true && no == false && !missing && !empty && word == "aβ" && n == 42 && flag == false);
        for (auto key : {"quoted","literal","yes","no","decimal","real","object","array","word"})
            rejected(number(key));
        rejected(number("overflow"), true);
        for (std::string_view key : {"zero","one","flag","word","object","array"})
            rejected(json_value<bool>(doc,{key}));
        for (std::string_view key : {"yes","number","object","array"})
            rejected(json_value<std::string>(doc,{key}));
        auto zero = require(tx.make_savepoint());
        CHECK(!refql::execute(db,q.project(number("number") / number("zero"))));
        require(zero.rollback());
        require(zero.commit());
    };
    check(data);
    check(raw);
    rejected(json_value<int>(raw, {"exp"}));
    auto root = [&](int key) {
        return require(refql::one(db, refql::select<product>().where(id == key).project(
            json_value<bool>(raw), json_value<bool>(data)))).value();
    };
    auto [a,b] = root(4);
    CHECK(a == false && b == false);
    auto [c,d] = root(5);
    CHECK(!c && !d);
    auto dyn = refql::dynamic_select<product>();
    auto input = require(dyn.resolve_as<std::optional<refql::json>>("raw"));
    dyn.where(id == 3);
    auto result = dyn.project(json_value<int>(input,{"number"}),json_value<bool>(input,{"no"}),
                              json_value<std::string>(input,{"quoted"}));
    auto [v,f,s] = require(refql::one(db,result)).value();
    CHECK(v == 42 && f == false && s == "42");
    require(mark.rollback());
    require(mark.commit());
}

void failures(auto& db, auto& tx)
{
    auto fails = [&](auto work) {
        auto mark = require(tx.make_savepoint());
        CHECK(!work());
        require(mark.rollback());
        require(mark.commit());
    };
    auto q = refql::select<product>().where(id == 1);
    auto bad = [&](auto expr) { fails([&] { return refql::execute(db,q.project(expr)); }); };
    bad(json_value<int>(data,{"available"}));
    bad(json_value<int>(data,{"tags",0}));
    bad(json_value<bool>(data,memory));
    bad(json_value<std::string>(data,{"tags"}));
    bad(json_value<int>(data,{-1}));
    bad(refql::json_array_length(data,memory));
    bad(refql::json_append(data,memory,4));
    bad(refql::json_remove(data,{}));
    bad(refql::json_insert(data,{"tags",0},42));
    bad(json_value<std::int8_t>(refql::json_set(data,{"n"},128),{"n"}));
    fails([&] { return refql::insert(db, product{3,refql::jsonb{"{"},{}}); });
    fails([&] { return refql::insert(db, product{3,refql::jsonb{},refql::json{"{x:1}"}}); });
#ifdef DB_sqlite
    // Simulate an externally corrupted table and check all projection paths.
    require(db.execute("PRAGMA ignore_check_constraints = ON"));
    require(db.execute("UPDATE product SET data='{}', raw='{' WHERE id=1"));
    require(db.execute("PRAGMA ignore_check_constraints = OFF"));
    CHECK(!refql::execute(db,q));
    CHECK(!refql::execute(db,q.project(raw)));
    auto dyn = refql::dynamic_select<product>();
    auto doc = require(dyn.resolve_as<refql::jsonb>("data"));
    CHECK(!refql::execute(db,dyn.project(doc)));
    auto text = require(dyn.resolve_as<std::optional<refql::json>>("raw"));
    CHECK(!refql::execute(db,dyn.project(text)));
    require(refql::update(db,product{1,refql::jsonb{sample},refql::json{sample}}));
#endif
    CHECK(require(refql::execute(db,refql::select<product>())).size() == 2);
}

void change(auto& db)
{
    auto q1 = refql::select<product>().where(id == 1);
    auto [missing, unchanged, nested, preserved] = require(refql::one(db,q1.project(
        refql::json_exists(refql::json_set(data,{"absent","k"},1), {"absent"}),
        refql::json_array_length(refql::json_set(data,{"tags",3},"x"),{"tags"}),
        refql::json_type(refql::json_append(data,{"tags"},refql::json{"[1]"}),{"tags",2}),
        json_value<std::string>(refql::json_set(raw,{"s"},"null"), {"s"})))).value();
    CHECK(!missing && unchanged == 2 && nested == json_kind::array && preserved == "null");
    auto altered = refql::json_set(data, memory, refql::coalesce(json_value<int>(data, memory), 0) + 1);
    auto write = refql::update<product>().set(data, altered).where(id == 1)
        .returning(json_value<int>(data, memory));
    CHECK(require(refql::execute(db, write)).front() == 33);
    auto q = refql::select<product>().where(id == 1);
    auto test = [&](auto item, auto path, auto expected) {
        auto updated = refql::update<product>().set(data, item).where(id == 1);
        require(refql::execute(db, updated));
        CHECK(require(refql::one(db, q.project(json_value<decltype(expected)>(data,path)))).value() == expected);
    };
    test(refql::json_insert(data,{"n"},1),refql::json_path{"n"},1);
    test(refql::json_insert(data,{"n"},2),refql::json_path{"n"},1);
    test(refql::json_replace(data,{"n"},true),refql::json_path{"n"},true);
    test(refql::json_append(data,{"tags"},"c"),refql::json_path{"tags",2},std::string{"c"});
    test(refql::json_array_insert(data,{"tags",1},5),refql::json_path{"tags",1},5);
    test(refql::json_remove(data,{"tags",1}),refql::json_path{"tags",1},std::string{"b"});
    test(refql::json_set(data,{"child"},refql::json{R"({"n":7})"}),refql::json_path{"child","n"},7);
    auto edit = refql::dynamic_update<product>();
    auto doc = require(edit.resolve_as<refql::jsonb>("data"));
    auto query = edit.set(data, refql::json_set(doc,{"child"},refql::json_null)).where(id == 1)
        .returning(refql::json_is_null(data,{"child"}));
    CHECK(require(refql::execute(db,query)).front());
    auto upsert = refql::upsert(product{1,refql::jsonb{"{}"},{}})
        .set(data, refql::json_set(data,{"extra"},true)).returning(data);
    CHECK(require(refql::execute(db,upsert)).front().text().find("extra") != std::string_view::npos);
}
}

int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    schema(db);
    storage(db);
    expressions(db);
    relationships(db);
    scalar_checks(db,tx);
    failures(db,tx);
    change(db);
    require(tx.rollback());
}
