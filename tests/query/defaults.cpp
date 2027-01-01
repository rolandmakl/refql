#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
#include <refql/sqlite/parser.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
#include <refql/postgres/parser.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/pmr.hpp>

namespace {
using test::require;
using issue = refql::schema_issue_kind;

struct line
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::unique{}]] std::string product;
    [[=refql::column{"unit price"}]] int price;
    [[=refql::default_value{1}]] int qty;
    [[=refql::generated_column{refql::field<^^line::qty> * refql::field<^^line::price>}]] int total;
    [[=refql::default_value{"buyer's choice"}]] std::optional<std::string> note;
    [[=refql::default_value{true}]] bool enabled;
    [[=refql::default_expression{refql::current_timestamp}]] std::chrono::sys_seconds created;
};

constexpr auto id = refql::field<^^line::id>;
constexpr auto product = refql::field<^^line::product>;
constexpr auto price = refql::field<^^line::price>;
constexpr auto qty = refql::field<^^line::qty>;
constexpr auto total = refql::field<^^line::total>;
constexpr auto note = refql::field<^^line::note>;
constexpr auto enabled = refql::field<^^line::enabled>;
constexpr auto created = refql::field<^^line::created>;

template<class Command, class F>
concept settable = requires(Command q, F field) { q.set(field, 3); };
using initial = decltype(refql::insert<line>());
static_assert(!initial::ready && !settable<initial, decltype(total)> && !settable<initial, decltype(id)>);
static_assert(!settable<decltype(refql::insert<line>().set(qty, 2)), decltype(qty)>);
static_assert(!settable<decltype(refql::update<line>()), decltype(total)>);
static_assert(!settable<decltype(refql::dynamic_update<line>()), decltype(total)>);

struct automatic
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::default_value{-3}]] int amount;
    [[=refql::default_value{1.25}]] double factor;
    [[=refql::default_expression{refql::current_date}]] std::string day;
    [[=refql::default_expression{refql::current_time}]] std::string time;
};

struct virtual_line
{
    int qty;
    [[=refql::generated_column{refql::field<^^virtual_line::qty> * 2, refql::generation_storage::virtual_}]] int total;
};

template<class T>
void validate(driver::connection& db)
{
    auto report = require(refql::validate_table<T>(db));
    for (auto& i : report.issues)
        std::cerr << i.column << " expected " << i.expected << " got " << i.actual << '\n';
    CHECK(report.valid());
}

void schema(driver::connection& db)
{
    require(refql::create_table<line>(db));
    validate<line>(db);
    static_assert(driver::detail::definition<line>().expressions.size() == 5);
    auto expressions = require(refql::inspect_expressions<line>(db));
    CHECK(expressions.size() == 5);
    CHECK(expressions[1].context == refql::sql::ast::context::generated_column);
    CHECK(expressions[1].storage == refql::generation_storage::stored);
    require(refql::create_table<automatic>(db));
    validate<automatic>(db);
    CHECK(require(refql::execute(db, refql::insert<automatic>())) == 1);
    auto row = require(refql::find<automatic>(db, std::int64_t{1})).value();
    CHECK(row.amount == -3 && row.factor == 1.25 && !row.day.empty() && !row.time.empty());
#ifdef DB_sqlite
    require(refql::create_table<virtual_line>(db));
    validate<virtual_line>(db);
    CHECK(require(refql::inspect_expressions<virtual_line>(db))[0].storage == refql::generation_storage::virtual_);
#else
    CHECK(!refql::create_table<virtual_line>(db));
#endif
}

void partial(driver::connection& db)
{
    auto command = refql::insert<line>().set(product, "Keyboard").set(price, 120);
    auto rows = require(refql::execute(db, command.returning(id, qty, total, note, enabled, created)));
    auto [key, count, amount, text, active, time] = rows.at(0);
    CHECK(key == 1 && count == 1 && amount == 120 && text == "buyer's choice" && active);
    CHECK(time.time_since_epoch().count() > 0);
    auto add = refql::dynamic_insert<line>();
    std::string label = "Pencil";
    require(add.set("product", std::string_view(label)));
    label.clear();
    require(add.set(require(add.resolve("unit price")), 7));
    add.set(qty, 0).set(note, std::nullopt);
    auto prepared = require(refql::prepare_insert(db, add.returning(product, total, note)));
    std::pmr::monotonic_buffer_resource arena;
    auto saved = require(prepared.execute(add.returning(product, total, note), refql::pmr::memory_resource{arena}));
    CHECK(std::get<0>(saved[0]) == "Pencil" && std::get<0>(saved[0]).get_allocator().resource() == &arena);
    CHECK(std::get<1>(saved[0]) == 0 && !std::get<2>(saved[0]));
    auto other = refql::dynamic_insert<line>().set(price, 2).set(product, "different");
    CHECK(!prepared.execute(other.returning(product, total, note)));
    CHECK(!refql::execute(db, refql::dynamic_insert<line>().set(qty, 0)));
    for (auto name : {"total", "id", "made up", "qty", "product"}) {
        auto bad = refql::dynamic_insert<line>().set(qty, 1).set(product, "bad").set(price, 1);
        CHECK(!bad.set(name, 7));
        CHECK(!refql::execute(db, bad));
    }
    auto change = refql::dynamic_update<line>();
    CHECK(!change.set("total", 3));
    CHECK(require(refql::execute(db, refql::update<line>().set(qty, 3).where(id == key).returning(total))).at(0) == 360);
}

void records(driver::connection& db)
{
    line value{0, "Mouse", 10, 4, -1, {}, false, {}};
    auto add = refql::insert(value).omit(qty, note, created);
    CHECK(require(refql::execute(db, add.returning(total))).at(0) == 10);
    value.price = 11;
    auto merge = require(refql::dynamic_upsert(value, "product"));
    require(merge.omit("qty"));
    CHECK(require(refql::execute(db, merge.returning(total))).at(0) == 11);
    auto omitted = refql::upsert(value, product).omit(qty, note);
    CHECK(require(refql::execute(db, omitted.returning(total))).at(0) == 11);
    CHECK(!merge.set("total", 99));
    CHECK(!refql::execute(db, merge));
    value.product = "Desk";
    value.id = require(refql::insert(db, value));
    CHECK(require(refql::find<line>(db, value.id))->total == 44);
    value.qty = 0;
    CHECK(require(refql::update(db, value)) == 1);
    CHECK(require(refql::find<line>(db, value.id))->total == 0);

    std::array<line, 2> bulk{value, value};
    bulk[0].product = "a";
    bulk[1].product = "b";
    auto keys = require(refql::insert_many(db, bulk));
    CHECK(keys.size() == 2 && keys[0] < keys[1]);
    for (int i = 0; i < 2; ++i) {
        bulk[i].id = keys[i];
        bulk[i].qty = i + 2;
    }
    CHECK(require(refql::update_many(db, bulk)) == 2);
    CHECK(require(refql::find<line>(db, keys[1]))->total == 33);
    bulk[0].product = "c";
    bulk[1].product = "d";
    require(refql::insert_many(db, bulk, refql::without_keys));
#ifdef DB_postgres
    bulk[0].product = "e";
    bulk[1].product = "f";
    require(refql::insert_many(db, bulk, refql::without_keys | driver::binary_copy{}));
    constexpr auto policy = driver::pipelined{2};
#else
    constexpr auto policy = driver::rowid_keys{};
#endif
    bulk[0].product = "g";
    bulk[1].product = "h";
    auto returned = require(refql::insert_many(db, bulk, policy));
    CHECK(returned.size() == 2 && returned.front() < returned.back());
    CHECK(require(refql::find<line>(db, returned.back()))->total == 33);
}

struct archive
{
    int price;
    [[=refql::default_value{3}]] int qty;
    [[=refql::generated_column{refql::field<^^archive::price> * refql::field<^^archive::qty>}]] int total;
};

void copy(driver::connection& db)
{
    require(refql::create_table<archive>(db));
    auto source = refql::select<line>().where(product == "Keyboard").project(price);
    auto add = refql::insert_select<archive>(source, refql::field<^^archive::price>);
    CHECK(require(refql::execute(db, add.returning(refql::field<^^archive::total>))).at(0) == 360);
    auto resolve = [](auto name) { return require(refql::dynamic_field<archive>::resolve(name)); };
    CHECK(!refql::dynamic_insert_select<archive>(source, std::array{resolve("total")}));
    auto dynamic = require(refql::dynamic_insert_select<archive>(source, std::array{resolve("price")}));
    CHECK(require(refql::execute(db, dynamic)) == 1);
    require(db.execute("DROP TABLE archive"));
    require(db.execute("CREATE TABLE archive(price INTEGER NOT NULL DEFAULT 0, qty INTEGER NOT NULL DEFAULT 4,"
                       " total INTEGER GENERATED ALWAYS AS (price + qty) STORED NOT NULL)"));
    auto report = require(refql::validate_table<archive>(db));
    for (auto kind : {issue::unexpected_default, issue::default_mismatch, issue::generation_mismatch})
        CHECK(std::ranges::contains(report.issues, kind, &refql::schema_issue::kind));

    require(db.execute("DROP TABLE archive"));
    require(db.execute("CREATE TABLE archive(price INTEGER NOT NULL, qty INTEGER NOT NULL, total INTEGER NOT NULL)"));
    report = require(refql::validate_table<archive>(db, refql::validation_mode::compatible));
    CHECK(std::ranges::contains(report.issues, issue::missing_default, &refql::schema_issue::kind));
    CHECK(std::ranges::contains(report.issues, issue::generation_mismatch, &refql::schema_issue::kind));

    require(db.execute("DROP TABLE archive"));
    require(db.execute("CREATE TABLE archive(price INTEGER NOT NULL DEFAULT 0, qty INTEGER NOT NULL DEFAULT 3,"
                       " total INTEGER GENERATED ALWAYS AS ((price * qty)) "
#ifdef DB_sqlite
                       "VIRTUAL"
#else
                       "STORED"
#endif
                       " NOT NULL)"));
    report = require(refql::validate_table<archive>(db));
    CHECK(std::ranges::contains(report.issues, issue::unexpected_default, &refql::schema_issue::kind));
#ifdef DB_sqlite
    CHECK(std::ranges::contains(report.issues, issue::generation_storage_mismatch, &refql::schema_issue::kind));
#endif
    CHECK(require(refql::validate_table<archive>(db, refql::validation_mode::compatible)).valid());

    require(db.execute("DROP TABLE archive"));
    require(db.execute("CREATE TABLE archive(price INTEGER NOT NULL, qty INTEGER NOT NULL DEFAULT (CAST(abs(random()) AS INTEGER)),"
                       " total INTEGER GENERATED ALWAYS AS (price * qty) STORED NOT NULL)"));
    report = require(refql::validate_table<archive>(db));
    CHECK(std::ranges::contains(report.issues, issue::expression_indeterminate, &refql::schema_issue::kind));
}

struct category { [[=refql::primary_key{}]] int id; };
struct child
{
    [[=refql::primary_key{}]] int id;
    [[=refql::default_value{1}, =refql::foreign_key{^^category::id, refql::referential_action::set_default}]]
    int parent;
};

void references(driver::connection& db)
{
    require(refql::create_table<category>(db));
    require(refql::create_table<child>(db));
    validate<child>(db);
    require(refql::insert(db, category{1}));
    require(refql::insert(db, category{2}));
    require(refql::insert(db, child{3, 2}));
    require(refql::erase<category>(db, 2));
    CHECK(require(refql::find<child>(db, 3))->parent == 1);
}

} // namespace

int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    schema(db);
    partial(db);
    records(db);
    copy(db);
    references(db);
    require(tx.rollback());
}
