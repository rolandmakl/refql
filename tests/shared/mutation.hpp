#ifndef REFQL_TEST_MUTATION_H
#define REFQL_TEST_MUTATION_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace mutation_tests {

struct [[=refql::table{"group \"by"}]] item
{
    std::string name;
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"or\"der"}]] std::optional<int> score;
    [[=refql::transient{}]] int scratch;
};

struct other { int id; };

struct account
{
    [[=refql::primary_key{}]] int key;
    [[=refql::unique{}]] std::uint64_t number;
};

constexpr auto id = refql::field<^^item::id>;
constexpr auto name = refql::field<^^item::name>;
constexpr auto score = refql::field<^^item::score>;
constexpr auto foreign = refql::field<^^other::id>;

template<class Q, class F, class V>
concept can_set = requires(Q q, F field, V value) { q.set(field, value); };

template<class Q, class P>
concept can_filter = requires(Q q, P predicate) { q.where(predicate); };

template<class DB, class Q>
concept runnable = requires(DB& db, Q q) { refql::execute(db, q); };

void run(auto& db)
{
    using test::require;
    using refql::execute;
    using DB = std::remove_reference_t<decltype(db)>;
    using update = decltype(refql::update<item>());
    using dynamic = decltype(refql::dynamic_update<item>());
    static_assert(!can_set<update, decltype(id), int> && !can_set<dynamic, decltype(id), int>);
    static_assert(!can_set<update, decltype(foreign), int>);
    static_assert(!can_set<update, decltype(name), std::nullopt_t>);
    static_assert(!can_set<dynamic, decltype(score), double>);
    static_assert(!can_set<decltype(refql::update<item>().set(score, 1)), decltype(score), int>);
    static_assert(!can_set<decltype(refql::erase<item>()), decltype(name), std::string>);
    static_assert(!can_filter<update, decltype(foreign == 1)>);
    static_assert(!can_filter<dynamic, decltype(foreign == 1)>);
    static_assert(!runnable<DB, decltype(refql::erase<item>())>);
    static_assert(!runnable<DB, decltype(refql::update<item>().set(name, "x"))>);
    static_assert(!runnable<DB, decltype(refql::update<item>().where(id == 1))>);

    auto tx = require(db.begin_transaction());
    require(refql::create_table<item>(db));
    const item data[] = {{"A", 1, 1, 0}, {"B", 2, {}, 0}, {"C", 3, 3, 0}, {"D", 4, 4, 0}};
    require(refql::insert_many(db, data, refql::without_keys));

    auto get = [&](int key) { return require(refql::find<item>(db, key)).value(); };
    std::string text = "O'Neil; --";
    auto typed = refql::update<item>().where(score.is_null() || id == 3)
        .set(score, 10).set(name, std::string_view(text)).where(!(id == 3));
    text.clear();
    auto prepared = require(refql::prepare_update(db, typed));
    CHECK(require(prepared.execute(typed)) == 1);
    CHECK(get(2).score == 10 && get(2).name == "O'Neil; --" && get(3).score == 3);
    CHECK(require(prepared.execute(typed)) == 0);

    auto base = refql::update<item>().set(name, "resolved");
    auto selected = require(base.resolve("id"));
    CHECK(require(execute(db, base.where(require(selected.equal(4))))) == 1);
    CHECK(get(4).name == "resolved");
    auto mixed = refql::update<item>().set(score, std::nullopt).where(id.in({2, 4})).set(name, "mixed");
    CHECK(require(execute(db, mixed)) == 2);
    CHECK(!get(2).score && !get(4).score && get(2).name == "mixed");
    auto edit = refql::update<item>().set(name, "dynamic").where(id > 0).dynamic();
    CHECK(!edit.resolve("score") && !edit.resolve("scratch") && !edit.resolve("id OR 1"));
    auto runtime = require(edit.resolve("or\"der"));
    require(edit.set(runtime, std::optional{11}));
    edit.where(require(runtime.is_null()));
    auto plan = require(refql::prepare_update(db, edit));
    CHECK(require(plan.execute(edit)) == 2);
    CHECK(get(4).score == 11 && get(4).name == "dynamic");
    auto fresh = refql::dynamic_update<item>();
    require(fresh.set("name", "replacement"));
    require(fresh.set("or\"der", std::nullopt));
    fresh.where(id > 3).where(score.is_null());
    CHECK(require(plan.execute(fresh)) == 0);
    auto reordered = refql::dynamic_update<item>().set(score, 1).set(name, "x")
        .where(id > 0).where(score.is_null());
    CHECK(!plan.execute(reordered));
    auto different = refql::dynamic_update<item>().set(score, 8).where(id == 3);
    CHECK(!plan.execute(different));
    CHECK(require(plan.execute(edit)) == 0);
    auto unsafe = refql::dynamic_update<item>().set(score, 8);
    CHECK(!execute(db, unsafe) && !refql::prepare_update(db, unsafe));
    unsafe.where(id == 1);
    CHECK(!unsafe.set("id", 100));
    CHECK(!execute(db, unsafe) && get(1).score == 1);
    auto bad = refql::dynamic_update<item>();
    CHECK(!bad.set("name", 3));
    auto unknown = refql::dynamic_update<item>();
    CHECK(!unknown.set("name = 1", "oops"));
    auto duplicate = refql::dynamic_update<item>().set(name, "x").set(name, "y").all_rows();
    CHECK(!execute(db, duplicate));
    auto missing = refql::dynamic_update<item>().where(id == 1);
    CHECK(!execute(db, missing));
    auto unbounded = refql::dynamic_erase<item>();
    CHECK(!execute(db, unbounded));
    unbounded.where(id == 1).all_rows();
    CHECK(!execute(db, unbounded));

    auto erase = refql::dynamic_erase<item>();
    erase.where(require(require(erase.resolve("id")).in({2, 4})));
    auto remove = require(refql::prepare_erase(db, erase));
    CHECK(!remove.execute(refql::dynamic_erase<item>().where(id.in({3}))));
    CHECK(require(remove.execute(erase)) == 2);
    CHECK(require(remove.execute(erase)) == 0);
    CHECK(require(remove.execute(refql::dynamic_erase<item>().where(id.in({-1, 2})))) == 0);
    auto later = refql::update<item>().set(score, std::optional{100}).where(id == 1);
    auto again = require(refql::prepare_update(db, later));
    CHECK(require(again.execute(refql::update<item>().set(score, 30).where(id == 3))) == 1);
    CHECK(get(3).score == 30 && get(1).score == 1);
    CHECK(require(execute(db, refql::erase<item>().where(id.in({})))) == 0);
    CHECK(require(execute(db, refql::update<item>().set(score, std::nullopt).all_rows())) == 2);
    CHECK(require(execute(db, refql::erase<item>().where(score.is_null() && id < 3))) == 1);
    CHECK(require(execute(db, refql::erase<item>().all_rows())) == 1);
    require(refql::create_table<other>(db));
    require(db.execute("INSERT INTO \"other\" VALUES (7), (8)"));
    CHECK(require(execute(db, refql::update<other>().set(foreign, 9).where(foreign == 8))) == 1);
    CHECK(require(execute(db, refql::erase<other>().where(foreign == 9))) == 1);
    require(refql::create_table<account>(db));
    const account accounts[] = {{1, 10}, {2, 20}};
    require(refql::insert_many(db, accounts, refql::without_keys));
    auto renumber = [](std::uint64_t value) {
        return refql::update<account>().set(refql::field<^^account::number>, value)
            .where(refql::field<^^account::key> == 1);
    };
    auto numbers = require(refql::prepare_update(db, renumber(30)));
    CHECK(!numbers.execute(renumber(UINT64_MAX)));
    CHECK(require(refql::find<account>(db, 1))->number == 10);
    require(db.execute("SAVEPOINT renumber"));
    CHECK(!numbers.execute(renumber(20)));
    require(db.execute("ROLLBACK TO renumber"));
    CHECK(require(numbers.execute(renumber(30))) == 1);
    CHECK(require(refql::find<account>(db, 1))->number == 30);
    require(db.execute("ROLLBACK TO renumber"));
    CHECK(require(refql::find<account>(db, 1))->number == 10);
    require(tx.rollback());
    CHECK(!require(refql::validate_table<item>(db)).valid());
}

} // namespace mutation_tests

#endif // REFQL_TEST_MUTATION_H
