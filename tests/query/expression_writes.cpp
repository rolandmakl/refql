#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/relationships.hpp>

namespace {
using test::require;
struct item {
    [[=refql::primary_key{}]] int id;
    int units;
    int price;
    std::string name;
    std::optional<int> adjustment;
    std::int64_t sold;
};
struct sale {
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^item::id}]] int product;
    int qty;
};
struct label { std::string title; int total; };
struct archive { [[=refql::primary_key{}]] int id; std::string title; };
constexpr auto id = refql::field<^^item::id>;
constexpr auto units = refql::field<^^item::units>;
constexpr auto price = refql::field<^^item::price>;
constexpr auto name = refql::field<^^item::name>;
constexpr auto adjustment = refql::field<^^item::adjustment>;
constexpr auto sold = refql::field<^^item::sold>;
constexpr auto qty = refql::field<^^sale::qty>;
constexpr auto product = refql::field<^^sale::product>;
constexpr auto sales = refql::to_many(refql::relationship_of<^^sale::product>);

void writes(driver::connection& db)
{
    auto build = [](int extra, std::string suffix) {
        auto amount = (units + extra) * refql::coalesce(adjustment, 2);
        return refql::update<item>().set(units, amount).set(name, refql::upper(name))
            .where(id == 1).returning<label>(
                refql::into<^^label::title>(refql::concat(name, std::string_view(suffix))),
                refql::into<^^label::total>(units * (price + 1)));
    };
    auto plan = require(refql::prepare_update(db, build(0, "?")));
    std::pmr::monotonic_buffer_resource arena;
    auto values = require(plan.execute(build(1, "!"), refql::pmr::memory_resource{arena}));
    CHECK(values.size() == 1 && values[0].title == "APPLE!" && values[0].total == 30);
    CHECK(values[0].title.get_allocator().resource() == &arena);

    auto dynamic = [](std::string_view source, std::string_view output, int offset) {
        auto q = refql::dynamic_update<item>();
        auto x = require(q.resolve_as<int>(source));
        auto y = require(q.resolve_as<int>(output));
        q.set(name, "Pear");
        require(q.set("units", (x + offset) * 2));
        q.set(price, price + 1);
        q.set(adjustment, refql::case_when(units > 0, units + offset));
        q.where((id + 1) == 3);
        refql::dynamic_predicate<item> test = (x + 1) > 7;
        return q.returning(y + offset, refql::concat(name, "'"), refql::case_when(test, adjustment));
    };
    auto update = require(refql::prepare_update(db, dynamic("units", "price", 1)));
    CHECK(!update.execute(dynamic("price", "price", 1)));
    CHECK(!update.execute(dynamic("units", "units", 1)));
    auto changed = require(update.execute(dynamic("units", "price", 2)));
    CHECK((changed.front() == std::tuple{8, std::string("Pear'"), std::optional<int>{5}}));
    auto reject = refql::dynamic_update<item>();
    CHECK(!reject.set("units", adjustment + 1));
    CHECK(!refql::execute(db, reject.all_rows()));

    auto mixed = [](std::string_view column) {
        auto q = refql::update<item>().set(name, refql::trim(name)).dynamic().where(id == 1);
        return require(q.returning(std::array{require(q.resolve(column))}, refql::concat(name, ".")));
    };
    auto mixed_plan = require(refql::prepare_update(db, mixed("id")));
    CHECK(!mixed_plan.execute(mixed("units")));
    auto output = require(mixed_plan.execute(mixed("id"), refql::pmr::memory_resource{arena}));
    CHECK(std::get<1>(output.front()) == "APPLE.");
    CHECK(std::get<1>(output.front()).get_allocator().resource() == &arena);

    auto del = refql::erase<item>().where(id == 3).returning(units + 3, refql::lower(name));
    auto erase = require(refql::prepare_erase(db, del));
    CHECK((require(erase.execute(del)).front() == std::tuple{7, std::string("plum")}));
}

void inserts(driver::connection& db)
{
    auto add = [](int key, int delta) {
        return refql::insert(item{key, 3, 5, "Lime", {}, 0})
            .returning(id + delta, refql::concat(name, "!"), refql::case_when(units == 3, price));
    };
    auto plan = require(refql::prepare_insert(db, add(8, 0)));
    CHECK((require(plan.execute(add(4, 2))).front() == std::tuple{6, std::string("Lime!"), std::optional<int>{5}}));
    auto upsert = refql::upsert(item{4, 6, 8, " Fig ", {}, 0});
    auto change = require(refql::prepare_insert(db, upsert));
    CHECK(!change.execute(upsert.do_nothing()));
    CHECK(require(change.execute(upsert)) == 1);
    auto adjusted = upsert.returning(refql::trim(name));
    CHECK(require(refql::execute(db, adjusted)).front() == "Fig");

    auto copy = [](std::string_view field, int offset) {
        auto q = refql::dynamic_select<item>();
        auto x = require(q.resolve_as<int>(field));
        auto input = q.where(id == 1).project(x + offset, refql::concat(name, "!"));
        return refql::insert_select<archive>(input).returning(refql::field<^^archive::id> + 4,
            refql::concat(refql::field<^^archive::title>, "?"));
    };
    auto prepared = require(refql::prepare_insert(db, copy("id", 1)));
    CHECK(!prepared.execute(copy("units", 1)));
    std::pmr::monotonic_buffer_resource arena;
    auto output = require(prepared.execute(copy("id", 100), refql::pmr::memory_resource{arena}));
    CHECK(std::get<0>(output.front()) == 105 && std::get<1>(output.front()) == "APPLE!?");
    CHECK(std::get<1>(output.front()).get_allocator().resource() == &arena);
}

void links(driver::connection& db)
{
    auto count = refql::related_count(sales.where(qty * 2 > 2));
    auto q = refql::select<item>().where((count + 1) > 1).order_by((count * 2).descending())
        .project(id, count + 10);
    CHECK((require(refql::execute(db, q)) == std::vector<std::tuple<int, std::int64_t>>{{1,12}, {2,11}}));
    auto update = refql::update<item>().set(sold, count + 1).where(id <= 2).returning(sold + 1);
    auto invalid = refql::erase<item>().where(id == 1).returning(count + 1);
    CHECK(!refql::prepare_erase(db, invalid));
    auto rows = require(refql::execute(db, update));
    std::ranges::sort(rows);
    CHECK((rows == std::vector<std::int64_t>{3, 4}));

    auto edge = sales.dynamic();
    auto n = require(edge.resolve_as<int>("qty"));
    auto children = edge.where(n + 1 > 2).order_by((n * 2).descending()).limit(1).project(n + 10);
    auto tree = refql::select<item>().order_by(id.ascending()).project(refql::lower(name)).include(children);
    auto plan = require(refql::prepare_select(db, tree));
    std::pmr::monotonic_buffer_resource arena;
    auto nested = require(plan.execute(tree, refql::pmr::memory_resource{arena}));
    CHECK(std::get<0>(nested[0]) == "apple" && std::get<1>(nested[0]).front() == 15);
    CHECK(std::get<1>(nested[2]).empty());
}

void compound(driver::connection& db)
{
    auto build = [](std::string_view field, int delta) {
        auto q = refql::dynamic_select<item>();
        auto x = require(q.resolve_as<int>(field));
        auto left = q.where(id > 0).order_by(id.ascending()).project(refql::concat(name, "!"));
        auto right = refql::select<sale>().where(qty >= 3).project(product + 1);
        return refql::where_exists(left, right, x + delta, product + 1);
    };
    auto plan = require(refql::prepare_select(db, build("id", 0)));
    CHECK(!plan.execute(build("units", 0)));
    CHECK((require(plan.execute(build("id", 1))) == std::vector<std::string>{"Apple!", "Pear!"}));
    auto ids = refql::select<item>().where(id > 0).order_by(id.ascending()).project(id);
    auto input = refql::select<sale>().where(qty == 5).project(product + 3);
    auto matches = refql::where_in(ids, id + 3, input);
    CHECK(require(refql::execute(db, matches)) == std::vector{1});
    auto remaining = refql::where_not_exists(ids, input, id + 2, product + 2);
    auto combined = refql::union_all(matches, remaining);
    auto rows = require(refql::execute(db, combined));
    std::ranges::sort(rows);
    CHECK(rows == std::vector({1, 2, 3}));

    auto joined = refql::select<item>().inner_join(refql::source<sale>, product).project(id);
    auto pairs = refql::where_exists(joined, input, qty + 1, qty + 1);
    CHECK(require(refql::execute(db, pairs)) == std::vector{1});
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
    require(refql::create_table<item>(db));
    require(refql::create_table<sale>(db));
    require(refql::create_table<archive>(db));
    require(db.execute("INSERT INTO item VALUES (1,2,4,'Apple',NULL,0),(2,3,5,'Pear',1,0),(3,4,6,'Plum',NULL,0)"));
    require(db.execute("INSERT INTO sale VALUES (1,1,2),(2,1,5),(3,2,3)"));
    compound(db);
    links(db);
    writes(db);
    inserts(db);
    require(tx.rollback());
}
