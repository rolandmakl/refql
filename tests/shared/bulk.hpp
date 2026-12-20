#pragma once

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

void run(auto& db)
{
    using test::require;
    auto tx = require(db.begin_transaction());
    std::vector<item> input;
    CHECK(require(refql::insert_many(db, input)).empty());
    static_assert(std::same_as<decltype(refql::insert_many_without_keys(db, input)), refql::result<std::int64_t>>);
    CHECK(require(refql::insert_many_without_keys(db, input)) == 0);
    require(refql::create_table<item>(db));
    require(refql::create_table<generated>(db));
    require(refql::create_table<automatic>(db));
    require(refql::create_table<tag>(db));
    CHECK(!refql::prepare_insert_many<item>(db, 0));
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
    CHECK(require(refql::insert_many_without_keys(db, std::array<automatic, 3>{})) == 3);
    CHECK(require(refql::list<automatic>(db)).size() == 5);

    // Two full groups and a tail. The ignored key must consume no parameter slot.
    std::vector<generated> more;
    for (int i = 0; i < 259; ++i)
        more.push_back({"a'--" + std::to_string(i), -9});
    CHECK(require(refql::insert_many_without_keys(db, std::as_const(more))) == 259);
    CHECK(require(refql::insert_many_without_keys(db, names)) == 3);
    auto stored = require(refql::list<generated>(db));
    CHECK(stored.size() == 265);
    for (const auto& value : more) {
        CHECK(value.id == -9);
        CHECK(std::ranges::count(stored, value.name, &generated::name) == 1);
    }
    CHECK(std::ranges::count(stored, std::string("same"), &generated::name) == 4);

    // The conflict is in the tail. Earlier groups remain in the caller's transaction.
    for (auto& value : input)
        value.id += 500;
    input.back().id = input.front().id;
    require(db.execute("SAVEPOINT bulk_error"));
    CHECK(!prepared.execute(input));
    require(db.execute("ROLLBACK TO bulk_error"));
    CHECK(!refql::insert_many_without_keys(db, input));
    require(db.execute("ROLLBACK TO bulk_error"));
    CHECK(!require(refql::find<item>(db, input.front().id)));
    input.back().id = -1;
    check_keys(require(prepared.execute(input)));
    for (auto& value : input)
        value.id += 3000;
    CHECK(require(refql::insert_many_without_keys(db, std::span(input))) == 259);
    auto items = require(refql::list<item>(db));
    for (const auto& value : input) {
        auto row = std::ranges::find(items, value.id, &item::id);
        CHECK(row != items.end() && row->score == value.score && row->name == value.name && row->scratch == 7);
    }
    require(tx.rollback());
    CHECK(!require(refql::validate_table<item>(db)).valid());
}

} // namespace bulk
