#ifndef REFQL_TEST_CHANGES_H
#define REFQL_TEST_CHANGES_H

#include <array>
#include <refql/crud.hpp>

namespace changes {

struct [[=refql::table{"bulk edits"}]] item
{
    std::optional<int> value;
    [[=refql::primary_key{}, =refql::column{"k\"ey"}]] int id;
    [[=refql::transient{}]] int scratch = 7;
    [[=refql::unique{}]] std::string name;
};

struct generated_edit
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
};

struct checked_change
{
    [[=refql::primary_key{}]] int key;
    std::uint64_t number;
};

struct token
{
    [[=refql::primary_key{}]] std::string key;
};

template<class DB, class T, class Policy>
concept updatable = requires(DB& db, std::vector<T>& rows, Policy options) {
    refql::update_many(db, rows, options);
    refql::prepare_update_many<T>(db, rows.size(), options);
};

template<class DB, class K, class Policy>
concept erasable = requires(DB& db, std::vector<K>& keys, Policy options) {
    refql::erase_many<item>(db, keys, options);
    refql::prepare_erase_many<item>(db, keys.size(), options);
};

void run(auto& db)
{
    using test::require;
    using refql::batch_size;
    using DB = std::remove_reference_t<decltype(db)>;
    static_assert(updatable<DB, item, batch_size>);
    static_assert(!updatable<DB, token, batch_size>);
    static_assert(!updatable<DB, item, decltype(refql::without_keys | batch_size{})>);
    static_assert(erasable<DB, int, batch_size>);
    static_assert(!erasable<DB, double, batch_size>);
    static_assert(!erasable<DB, int, refql::without_keys_t>);

    auto tx = require(db.begin_transaction());
    std::vector<item> rows;
    std::vector<int> keys;
    CHECK(require(refql::update_many(db, rows, batch_size{0})) == 0);
    CHECK(require(refql::erase_many<item>(db, keys)) == 0);
    CHECK(require(refql::find_many<item>(db, keys, batch_size{0})).empty());
    require(refql::create_table<item>(db));
    CHECK(!refql::prepare_find_many<item>(db, 0));
    CHECK(!refql::prepare_find_many<item>(db, 2, batch_size{0}));
    CHECK(!refql::prepare_update_many<item>(db, 0));
    CHECK(!refql::prepare_erase_many<item>(db, 2, batch_size{0}));
    for (int i = 0; i < 259; ++i) {
        rows.push_back({i, i, 99, "row " + std::to_string(i)});
        keys.push_back(i);
    }
    CHECK(require(refql::insert_many(db, rows, refql::without_keys)) == 259);
    const int lookups[] = {7, 7, -1, 0, 7, 258, 259};
    auto lookup = require(refql::prepare_find_many<item>(db, 7, batch_size{2}));
    static_assert(!std::copy_constructible<decltype(lookup)>);
    CHECK(!lookup.execute(std::span(lookups).first(6)));
    auto matches = require(lookup.execute(lookups));
    CHECK(matches.size() == 7 && !matches[2] && !matches[6]);
    CHECK(matches[0]->id == 7 && matches[1]->id == 7 && matches[4]->id == 7);
    matches[0]->name.clear();
    CHECK(matches[1]->name == "row 7" && matches[3]->id == 0 && matches[5]->id == 258);
    CHECK(matches[3]->scratch == 7);
    const int misses[] = {-1, -2, -3, -4, -5, -6, -7};
    for (auto& miss : require(lookup.execute(misses)))
        CHECK(!miss);
    CHECK(require(lookup.execute(lookups))[0]->name == "row 7");
    auto all = require(refql::find_many<item>(db, keys, refql::policy_set{batch_size{}}));
    CHECK(all.size() == keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
        CHECK(all[i] && all[i]->id == keys[i]);
    auto edits = require(refql::prepare_update_many<item>(db, rows.size(), refql::policy_set{batch_size{64}}));
    auto deletes = require(refql::prepare_erase_many<item>(db, rows.size(), batch_size{64}));
    static_assert(!std::copy_constructible<decltype(edits)> && !std::copy_constructible<decltype(deletes)>);
    auto moved = std::move(edits);
    CHECK(!moved.execute(std::span(rows).first(258)));
    CHECK(!deletes.execute(std::span(keys).first(258)));
    CHECK(!refql::update_many(db, rows, batch_size{0}));

    // Cross-group duplicates must fail before even the first row changes.
    rows.front().value = 42;
    rows.back().id = keys.back() = 0;
    CHECK(!moved.execute(rows) && !deletes.execute(keys));
    CHECK(require(refql::find<item>(db, 0))->value == 0);
    CHECK(require(refql::list<item>(db)).size() == 259);
    rows.back().id = keys.back() = 258;
    require(db.execute("SAVEPOINT before_edits"));
    rows.back().name = rows.front().name;
    CHECK(!moved.execute(rows));
    require(db.execute("ROLLBACK TO before_edits"));
    CHECK(require(refql::find<item>(db, 0))->value == 0);

    for (auto& row : rows) {
        row.name = "O'Neil " + std::to_string(row.id);
        row.value = row.id % 2 ? std::optional{-row.id} : std::nullopt;
    }
    std::ranges::reverse(rows);
    CHECK(require(moved.execute(rows)) == 259);
    CHECK(require(refql::update_many(db, std::as_const(rows), batch_size{})) == 259);
    for (auto i : {0, 1, 63, 64, 255, 258}) {
        auto stored = require(refql::find<item>(db, rows[i].id));
        CHECK(stored && stored->value == rows[i].value && stored->name == rows[i].name && stored->scratch == 7);
    }

    const int subset[] = {7, 42, -1};
    CHECK(require(refql::erase_many<item>(db, subset)) == 2);
    CHECK(require(moved.execute(rows)) == 257);
    CHECK(require(deletes.execute(keys)) == 257);
    CHECK(require(deletes.execute(keys)) == 0);
    CHECK(require(refql::list<item>(db)).empty());

    require(refql::create_table<generated_edit>(db));
    generated_edit generated[] = {{-1, "a"}, {-1, "b"}};
    auto ids = require(refql::insert_many(db, generated));
    for (int i = 0; i < 2; ++i)
        generated[i] = {ids[i], "changed"};
    CHECK(require(refql::update_many(db, generated)) == 2);
    const int generated_keys[] = {int(ids[1]), int(ids[0])};
    CHECK(require(refql::find_many<generated_edit>(db, generated_keys))[0]->id == ids[1]);
    CHECK(require(refql::find<generated_edit>(db, ids[1]))->label == "changed");
    CHECK(require(refql::erase_many<generated_edit>(db, ids, batch_size{1})) == 2);

    require(refql::create_table<token>(db));
    const std::string names[] = {"z", "x'--"};
    require(refql::insert(db, token{names[1]}));
    auto tokens = require(refql::find_many<token>(db, names));
    CHECK(!tokens[0] && tokens[1]->key == names[1]);
    CHECK(require(refql::erase_many<token>(db, names, batch_size{})) == 1);
    require(refql::create_table<checked_change>(db));
    checked_change values[] = {{1, 1}, {2, 2}};
    require(refql::insert_many(db, values, refql::without_keys));
    auto reads = require(refql::prepare_find_many<checked_change>(db, 2, batch_size{1}));
    const int pair[] = {1, 2};
    require(db.execute("UPDATE checked_change SET number = -1 WHERE key = 2"));
    auto bad_read = reads.execute(pair);
    CHECK(!bad_read && bad_read.error().message.contains("number"));
    require(db.execute("UPDATE checked_change SET number = 2 WHERE key = 2"));
    CHECK(require(reads.execute(pair))[1]->number == 2);
    auto checked = require(refql::prepare_update_many<checked_change>(db, 2, batch_size{1}));
    values[0].number = 123;
    values[1].number = UINT64_MAX;
    auto invalid = checked.execute(values);
    CHECK(!invalid && invalid.error().message.contains("number"));
    CHECK(require(refql::find<checked_change>(db, 1))->number == 123);
    CHECK(require(refql::find<checked_change>(db, 2))->number == 2);
    values[1].number = 456;
    CHECK(require(checked.execute(values)) == 2);
    CHECK(require(refql::find<checked_change>(db, 2))->number == 456);
    require(tx.rollback());
    CHECK(!require(refql::validate_table<item>(db)).valid());
}

} // namespace changes

#endif // REFQL_TEST_CHANGES_H
