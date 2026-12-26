#ifndef REFQL_TEST_BULK_H
#define REFQL_TEST_BULK_H

#include <array>
#include <refql/crud.hpp>

namespace bulk {

struct [[=refql::table{"bulk test"}]] item
{
    std::optional<int> score;
    [[=refql::transient{}]] int scratch = 7;
    [[=refql::primary_key{}, =refql::column{"k\"ey"}]] int id;
    std::string name;
};

struct generated
{
    std::string name;
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

struct automatic
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

struct tag
{
    [[=refql::primary_key{}]] std::string id;
};

template<class DB, class T, class Policy>
concept accepts = requires(DB& db, const std::vector<T>& rows, Policy options) {
    refql::insert_many(db, rows, options);
    refql::prepare_insert_many<T>(db, rows.size(), options);
};

struct unrelated { using policy_category = unrelated; };
using counted_batch = decltype(refql::without_keys | refql::batch_size{});

struct boundary
{
    [[=refql::primary_key{}]] int id;
};

// In autocommit, the first duplicate fails its whole statement. Count the
// preceding committed groups to observe the effective width in each mode.
void boundaries(auto& db, std::size_t automatic_prefix)
{
    using test::require;
    using refql::batch_size;
    using refql::without_keys;
    require(refql::create_table<boundary>(db));
    std::vector<boundary> rows(300);
    for (int i = 0; i < 300; ++i)
        rows[i].id = i;
    rows[200].id = 0;
    auto verify = [&](std::size_t prefix, auto... options) {
        CHECK(!refql::insert_many(db, rows, options...));
        CHECK(require(refql::list<boundary>(db)).size() == prefix);
        require(db.execute("DELETE FROM boundary"));
    };
    verify(128);
    verify(128, without_keys);
    verify(automatic_prefix, batch_size{});
    verify(automatic_prefix, without_keys | batch_size{});
    verify(192, batch_size{64});
    verify(192, batch_size{64} | without_keys);
    verify(0, without_keys | batch_size{256});
    verify(0, batch_size{0});
    verify(0, refql::policy_set{without_keys, batch_size{0}});
    require(db.execute("DROP TABLE boundary"));
}

void run(auto& db)
{
    using test::require;
    using refql::batch_size;
    using refql::without_keys;
    using DB = std::remove_reference_t<decltype(db)>;
    static_assert(accepts<DB, item, batch_size> && accepts<DB, generated, counted_batch>);
    static_assert(!accepts<DB, generated, batch_size> && !accepts<DB, automatic, counted_batch>);
    static_assert(!accepts<DB, generated, refql::policy_set<batch_size>>);
    static_assert(!accepts<DB, item, decltype(batch_size{} | unrelated{})>);
    static_assert(!accepts<DB, generated, decltype(without_keys | batch_size{} | unrelated{})>);
    auto tx = require(db.begin_transaction());
    std::vector<item> input;
    CHECK(require(refql::insert_many(db, input)).empty());
    static_assert(std::same_as<decltype(refql::insert_many(db, input, refql::without_keys)), refql::result<std::int64_t>>);
    CHECK(require(refql::insert_many(db, input, refql::without_keys)) == 0);
    const auto invalid = without_keys | batch_size{0};
    CHECK(require(refql::insert_many(db, input, invalid)) == 0);
    CHECK(require(refql::insert_many(db, input, batch_size{0})).empty());
    require(refql::create_table<item>(db));
    require(refql::create_table<generated>(db));
    require(refql::create_table<automatic>(db));
    require(refql::create_table<tag>(db));
    CHECK(!refql::prepare_insert_many<item>(db, 0));
    CHECK(!refql::prepare_insert_many<item>(db, 0, without_keys));
    CHECK(!refql::prepare_insert_many<item>(db, 1, invalid));
    CHECK(!refql::prepare_insert_many<item>(db, 1, batch_size{0}));
    for (int i = 0; i < 259; ++i)
        input.push_back({i % 2 ? std::optional{i} : std::nullopt, 99, 500 - i, "O'Neil " + std::to_string(i)});
    auto check_keys = [&](const auto& keys) {
        CHECK(keys.size() == input.size());
        for (std::size_t i = 0; i < keys.size(); ++i)
            CHECK(keys[i] == input[i].id);
        for (auto i : {0, 127, 128, 255, 258}) {
            auto value = require(refql::find<item>(db, keys[i]));
            CHECK(value && value->name == input[i].name && value->score == input[i].score);
            CHECK(value->scratch == 7 && input[i].scratch == 99);
        }
    };
    check_keys(require(refql::insert_many(db, std::as_const(input))));
    auto handle = require(refql::prepare_insert_many<item>(db, input.size()));
    static_assert(!std::copy_constructible<decltype(handle)>);
    auto prepared = std::move(handle);
    CHECK(!prepared.execute(std::span(input).first(258)));
    for (int i = 0; i < 2; ++i) {
        for (auto& value : input)
            value.id += 500;
        check_keys(require(prepared.execute(input)));
    }
    CHECK(require(refql::list<item>(db)).size() == input.size() * 3);
    const tag tags[] = {{"z"}, {"a'--"}, {"b"}};
    CHECK(require(refql::insert_many(db, tags)) == std::vector<std::string>({"z", "a'--", "b"}));

    std::array<generated, 3> names{{{"same", -9}, {"other", -9}, {"same", -9}}};
    auto ids = require(refql::insert_many(db, names));
    CHECK(ids.size() == 3 && ids[0] != ids[2]);
    for (int i = 0; i < 3; ++i) {
        CHECK(names[i].id == -9);
        CHECK(require(refql::find<generated>(db, ids[i]))->name == names[i].name);
    }
    auto issue = require(refql::prepare_insert_many<automatic>(db, 2));
    auto pair = require(issue.execute(std::array<automatic, 2>{}));
    CHECK(pair.size() == 2 && pair[0] != pair[1]);
    CHECK(require(refql::insert_many(db, std::array<automatic, 3>{}, refql::without_keys)) == 3);
    CHECK(require(refql::list<automatic>(db)).size() == 5);

    // Two full groups and a tail. The ignored key must consume no parameter slot.
    std::vector<generated> more;
    for (int i = 0; i < 259; ++i)
        more.push_back({"a'--" + std::to_string(i), -9});
    CHECK(require(refql::insert_many(db, std::as_const(more), refql::without_keys)) == 259);
    CHECK(require(refql::insert_many(db, names, refql::without_keys)) == 3);
    auto stored = require(refql::list<generated>(db));
    CHECK(stored.size() == 265);
    for (const auto& value : more) {
        CHECK(value.id == -9);
        CHECK(std::ranges::count(stored, value.name, &generated::name) == 1);
    }
    CHECK(std::ranges::count(stored, std::string("same"), &generated::name) == 4);

    CHECK(!refql::insert_many(db, more, invalid));
    auto settings = batch_size{64} | without_keys;
    auto counted = require(refql::prepare_insert_many<generated>(db, more.size(), settings));
    static_assert(!std::copy_constructible<decltype(counted)>);
    static_assert(std::same_as<decltype(counted.execute(more)), refql::result<std::int64_t>>);
    settings = batch_size{0} | without_keys;
    auto reused = std::move(counted);
    CHECK(!reused.execute(names));
    CHECK(require(reused.execute(more)) == 259);
    more.back().name = "rebound";
    CHECK(require(reused.execute(more)) == 259);
    CHECK(std::ranges::count(require(refql::list<generated>(db)), std::string("rebound"), &generated::name) == 1);
    auto defaults = require(refql::prepare_insert_many<automatic>(db, 2, refql::policy_set{without_keys}));
    CHECK(require(defaults.execute(std::array<automatic, 2>{})) == 2);

    // The conflict is in the tail. Earlier groups remain in the caller's transaction.
    for (auto& value : input)
        value.id += 500;
    input.back().id = input.front().id;
    require(db.execute("SAVEPOINT bulk_error"));
    CHECK(!prepared.execute(input));
    require(db.execute("ROLLBACK TO bulk_error"));
    CHECK(!refql::insert_many(db, input, refql::without_keys));
    require(db.execute("ROLLBACK TO bulk_error"));
    auto count_plan = require(refql::prepare_insert_many<item>(db, input.size(), without_keys | batch_size{64}));
    CHECK(!count_plan.execute(input));
    require(db.execute("ROLLBACK TO bulk_error"));
    CHECK(!require(refql::find<item>(db, input.front().id)));
    input.back().id = -1;
    check_keys(require(prepared.execute(input)));
    for (auto& value : input)
        value.id += 3000;
    CHECK(require(refql::insert_many(db, std::span(input), refql::without_keys)) == 259);
    auto items = require(refql::list<item>(db));
    for (const auto& value : input) {
        auto row = std::ranges::find(items, value.id, &item::id);
        CHECK(row != items.end() && row->score == value.score && row->name == value.name && row->scratch == 7);
    }
    for (auto& value : input)
        value.id += 10000;
    CHECK(require(count_plan.execute(input)) == 259);
    for (auto& value : input)
        value.id += 10000;
    auto supplied = require(refql::prepare_insert_many<item>(db, input.size(), refql::policy_set{batch_size{64}}));
    check_keys(require(supplied.execute(input)));
    require(tx.rollback());
    CHECK(!require(refql::validate_table<item>(db)).valid());
}

} // namespace bulk

#endif // REFQL_TEST_BULK_H
