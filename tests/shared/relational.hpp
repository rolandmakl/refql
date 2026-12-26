#ifndef REFQL_TEST_RELATIONAL_H
#define REFQL_TEST_RELATIONAL_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace relational {

struct [[=refql::composite_index{refql::desc("floor"), "id"}]] product
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"on hand"}]] int units;
    int floor;
    [[=refql::unique{}]] std::string name;
};

struct archive
{
    [[=refql::primary_key{.generated = true}]] std::int64_t key;
    int amount;
    [[=refql::unique{}]] std::string label;
};

struct reading
{
    [[=refql::primary_key{}]] int id;
    std::uint8_t channel;
    float voltage;
    std::optional<int> offset;
};

struct shipment
{
    [[=refql::primary_key{}]] int id;
    int item;
};

constexpr auto id = refql::field<^^product::id>;
constexpr auto units = refql::field<^^product::units>;
constexpr auto floor = refql::field<^^product::floor>;
constexpr auto name = refql::field<^^product::name>;
constexpr auto item = refql::field<^^shipment::item>;

template<class F>
concept conflict_target = requires(F f) { refql::upsert(product{}, f); };

template<class Q>
concept archives = requires(Q q) { refql::insert_select<archive>(q); };

template<class Q, class R>
concept can_union = requires(Q q, R r) { refql::union_all(q, r); };

template<class F, class G>
concept arithmetic = requires(F f, G g) { f + g; };

static_assert(conflict_target<decltype(id)> && !conflict_target<decltype(floor)>);
static_assert(!conflict_target<decltype(item)> && !conflict_target<decltype(refql::field<^^archive::key>)>);
static_assert(archives<decltype(refql::select<product>().project(units, name))>);
static_assert(!archives<decltype(refql::select<product>().project(name, id))>);
static_assert(!can_union<decltype(refql::select<product>().project(name)),
                         decltype(refql::select<shipment>().project(item))>);
static_assert(!arithmetic<decltype(name), int> && !arithmetic<decltype(units), double>);

void expressions(auto& db)
{
    using test::require;
    using refql::execute;
    auto q = refql::select<product>().where(units > floor && id.between(1, 3));
    CHECK(require(execute(db, q)).size() == 2);
    auto diff = q.order_by(id.ascending()).project(units - floor, units + 5);
    auto rows = require(execute(db, diff));
    CHECK((rows.size() == 2 && rows[0] == std::tuple{7,15}));
    auto plan = require(refql::prepare_select(db, diff));
    CHECK(require(plan.execute(diff)) == rows);
    auto d = refql::dynamic_select<product>();
    auto stock = require(d.resolve("on hand"));
    auto threshold = require(d.resolve("floor"));
    auto label = require(d.resolve("name"));
    CHECK(!stock.equal(label) && !stock.contains("x"));
    d.where(require(stock.greater(threshold))).where(require(stock.between(1, 10)));
    CHECK(require(execute(db, d.order_by(id.ascending()).project(units - floor, units + 5))) == rows);
    CHECK(require(execute(db, refql::select<product>().where(name.contains("%_!")))).size() == 1);
    CHECK(require(execute(db, refql::select<product>().where(name.starts_with("A") && name.ends_with("!")))).size() == 1);
    CHECK(require(execute(db, refql::dynamic_select<product>().where(require(label.like("B%"))))).size() == 1);
    auto unique = refql::select<product>().distinct().project(floor);
    CHECK(require(execute(db, unique)).size() == 2);
    CHECK(require(execute(db, refql::dynamic_select<product>().project(floor).distinct())).size() == 2);
    CHECK(require(execute(db, refql::select<product>().project(refql::count_distinct(floor)))).front() == 2);
    auto count = refql::dynamic_select<product>().project(refql::count_distinct(threshold));
    auto counted = require(refql::prepare_select(db, count));
    CHECK(require(counted.execute(count)).front() == 2);
    CHECK(!counted.execute(refql::dynamic_select<product>().project(refql::count_distinct(label))));
    auto grouped = refql::dynamic_select<product>().group_by(floor).distinct().project(refql::count_distinct(id));
    CHECK(require(execute(db, grouped)).size() == 2);
    CHECK(!execute(db, refql::select<product>().order_by(id.ascending()).distinct().project(name)));
    auto join = refql::select<product>().inner_join(refql::source<shipment>, id == item);
    CHECK(require(execute(db, join.project(name))).size() == 2);
    auto left = refql::dynamic_select<product>().where(id > 0)
        .left_join(refql::source<shipment>, id == item);
    CHECK(require(execute(db, left.project(item))).size() == 3);
    auto runtime = require(refql::dynamic_select<product>().inner_join(refql::source<shipment>, "id", "item"));
    CHECK(require(execute(db, runtime.project(name))).size() == 2);
    CHECK(!refql::dynamic_select<product>().inner_join(refql::source<shipment>, "name", "item"));
}

void reads(auto& db)
{
    using test::require;
    using refql::execute;
    auto all = refql::select<product>().where(id > 0).order_by(id.ascending()).project(id);
    auto none = refql::dynamic_select<product>().where(id > 3).project(id);
    CHECK(require(refql::exists(db, all)));
    CHECK(!require(refql::exists(db, none)));
    CHECK(require(refql::first(db, all)) == 1);
    CHECK(!refql::one(db, all));
    CHECK(!require(refql::one(db, none)));
    auto shipments = refql::dynamic_select<shipment>().where(item > 1);
    auto shipped = refql::where_exists(all, shipments, id, item);
    CHECK(require(refql::one(db, shipped)) == 2);
    CHECK(require(execute(db, refql::where_not_exists(all, shipments, id, item))) == (std::vector{1, 3}));
    CHECK(require(execute(db, refql::where_in(all, id, shipments.project(item)))) == std::vector{2});
    CHECK(!require(refql::exists(db, refql::where_exists(all, none))));
    auto source = refql::dynamic_select<product>();
    auto key = require(source.resolve("id"));
    auto other = require(shipments.resolve("item"));
    CHECK(!refql::where_exists(all, shipments, require(source.resolve("name")), other));
    auto dynamic = require(refql::where_exists(all, shipments, key, other));
    CHECK(require(refql::one(db, dynamic)) == 2);
    auto in = require(refql::where_in(all, key, require(shipments.project(other))));
    CHECK(require(refql::first(db, in)) == 2);
    auto a = require(source.project(key));
    auto b = require(source.project(require(source.resolve("floor"))));
    CHECK(!execute(db, refql::union_all(a, b)));
    auto batch = require(refql::execute_batch(db, refql::union_all(a, a)));
    CHECK(batch.size() == 6);
    auto page = refql::select<product>().order_by(floor.descending()).keyset().limit(2)
        .after(product{3,5,4,"Cat"}).project(id + 10);
    CHECK(require(execute(db, page)) == (std::vector{11,12}));
    CHECK(require(refql::exists(db, page)));
    auto two = refql::dynamic_select<product>().where(id > 1).order_by(id.ascending()).limit(1).project(id);
    int sum = 0;
    require(refql::for_each_view(db, refql::union_all(all, two), [&](int value) { sum += value; }));
    CHECK(sum == 8);
    CHECK(require(execute(db, refql::union_all(all, two))).size() == 4);
    CHECK(require(execute(db, refql::union_distinct(all, two))).size() == 3);
    CHECK(require(refql::one(db, refql::intersect(all, two))) == 2);
    CHECK(require(execute(db, refql::except(all, two))).size() == 2);
    CHECK(require(execute(db, refql::union_all(refql::except(all, two), shipped))).size() == 3);
}

void writes(auto& db, auto& transaction)
{
    using test::require;
    auto point = require(transaction.make_savepoint());
    auto q = refql::update<product>().set(units, units - 2).where(id == 1 && units >= 2).returning(id, units);
    auto prepared = require(refql::prepare_update(db, q));
    CHECK((require(prepared.execute(q)).front() == std::tuple{1, 8}));
    CHECK((require(refql::execute(db, q)).front() == std::tuple{1, 6}));
    auto dynamic = refql::dynamic_update<product>();
    auto rhs = require(dynamic.resolve("floor"));
    require(rhs.template visit<void>([&](auto f) requires requires { units + f; } {
        return dynamic.set("on hand", units + f);
    }));
    dynamic.where(id == 1);
    auto column = require(dynamic.resolve("on hand"));
    auto returning = require(dynamic.returning(column));
    auto changed = require(refql::execute(db, returning));
    CHECK(require(changed.front().get(units)) == 9);
    auto typed = refql::update<product>().set(units, units / 3).set(floor, 1).where(id == 1);
    CHECK(require(refql::execute(db, typed.dynamic())) == 1);
    auto deleted = refql::erase<product>().where(units == floor).returning(id);
    CHECK(require(refql::execute(db, deleted)) == std::vector<int>{2});
    auto safety = require(transaction.make_savepoint());
    CHECK(!refql::execute(db, refql::update<product>().set(units, units / 0).all_rows()));
    require(safety.rollback());
    CHECK(!refql::execute(db, refql::update<product>().set(units, units + 2147483647).all_rows()));
    require(safety.rollback());
    require(safety.commit());
    require(point.rollback());
}

void calculations(auto& db, auto& transaction)
{
    using test::require;
    constexpr auto channel = refql::field<^^reading::channel>;
    constexpr auto voltage = refql::field<^^reading::voltage>;
    constexpr auto offset = refql::field<^^reading::offset>;
    require(refql::create_table<reading>(db));
    require(refql::insert(db, reading{1, 5, 1.5f, std::nullopt}));
    auto q = refql::dynamic_select<reading>().project(channel + std::uint8_t{1}, voltage * 2.0f, offset + 1);
    auto plan = require(refql::prepare_select(db, q));
    auto rows = require(plan.execute(q));
    CHECK((rows.front() == std::tuple{std::uint8_t{6}, 3.0f, std::optional<int>{}}));
    auto wrong = refql::update<reading>().set(channel, channel - std::uint8_t{10}).all_rows();
    auto point = require(transaction.make_savepoint());
    CHECK(!refql::execute(db, wrong));
    require(point.rollback());
    require(point.commit());
    CHECK(require(refql::one(db, refql::select<reading>().project(channel))) == 5);
}

void inserts(auto& db)
{
    using test::require;
    using refql::execute;
    constexpr auto key = refql::field<^^archive::key>;
    constexpr auto amount = refql::field<^^archive::amount>;
    constexpr auto label = refql::field<^^archive::label>;
    auto source = refql::select<product>().where(id <= 2).project(units + 1, name);
    auto created = require(execute(db, refql::insert_select<archive>(source).returning(key, amount)));
    CHECK(created.size() == 2);
    auto change = refql::upsert(archive{0, 7, "Beta"}, label);
    CHECK(require(execute(db, change.do_nothing().returning(key))).empty());
    CHECK(require(execute(db, change.returning(amount))) == std::vector{7});
    CHECK(!refql::dynamic_upsert(archive{}, "amount"));
    auto other = require(refql::dynamic_upsert(archive{0, 9, "Beta"}, "label"));
    CHECK(require(execute(db, other)) == 1);
    auto d = refql::dynamic_select<product>().where(id == 3);
    auto fields = require(d.project(require(d.resolve("name")), require(d.resolve("on hand"))));
    auto dest = refql::dynamic_select<archive>();
    auto number = require(dest.resolve("amount"));
    auto text = require(dest.resolve("label"));
    CHECK(!refql::dynamic_insert_select<archive>(fields, std::array{number, text}));
    auto copy = require(refql::dynamic_insert_select<archive>(fields, std::array{text, number}));
    auto result = require(execute(db, require(copy.returning(text))));
    CHECK(require(result.front().get(label)) == "Cat");
    auto added = require(execute(db, refql::insert(archive{0, 1, "new"}).returning<archive>()));
    CHECK(added.size() == 1 && added.front().key > 0);
    CHECK(require(execute(db, refql::upsert(product{3, 5, 4, "Cat"}))) == 1);
    auto a = refql::dynamic_select<product>().where(id == 1).project(name, units);
    auto b = refql::select<product>().where(id == 3).project(name, units);
    require(execute(db, refql::erase<archive>().all_rows()));
    auto selected = refql::insert_select<archive>(refql::union_all(a, b), label, amount);
    CHECK(require(execute(db, selected)) == 2);
    auto erase = refql::dynamic_erase<archive>().where(amount > 5);
    auto returned = require(erase.returning(text));
    auto prepared = require(refql::prepare_erase(db, returned));
    CHECK(!prepared.execute(require(erase.returning(number))));
    CHECK(require(prepared.execute(returned)).size() == 1);
}

void run(auto& db)
{
    using test::require;
    auto transaction = require(db.begin_transaction());
    require(refql::create_table<archive>(db));
    require(refql::create_table<product>(db));
    require(refql::create_table<shipment>(db));
    require(refql::insert(db, product{1,10,3,"A%_!"}));
    require(refql::insert(db, product{2,3,3,"Beta"}));
    require(refql::insert(db, product{3,5,4,"Cat"}));
    require(refql::insert(db, shipment{1,1}));
    require(refql::insert(db, shipment{2,2}));
    expressions(db);
    reads(db);
    writes(db, transaction);
    calculations(db, transaction);
    inserts(db);
    require(transaction.rollback());
}

} // namespace relational

#endif // REFQL_TEST_RELATIONAL_H
