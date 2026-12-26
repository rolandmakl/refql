#ifndef REFQL_TEST_BATCH_H
#define REFQL_TEST_BATCH_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace batch_test {

struct item
{
    [[=refql::primary_key{}]] int id;
    std::string label;
    std::optional<int> score;
};

constexpr auto id = refql::field<^^item::id>;
constexpr auto label = refql::field<^^item::label>;
constexpr auto score = refql::field<^^item::score>;
using batch = refql::dynamic_batch<item>;
using row = refql::dynamic_row<item>;
using view = refql::dynamic_row_view<item>;

template<class R>
concept temporary_index = requires(R r) { std::move(r)[0]; };
template<class DB, class Q>
concept batchable = requires(DB& db, Q q) { refql::execute_batch(db, q); };
template<class R, class Slot>
concept borrows = requires(R&& r, Slot slot) { std::forward<R>(r).get_ref(slot); };

static_assert(std::ranges::forward_range<const batch> && std::ranges::sized_range<batch>);
static_assert(std::movable<batch> && !std::copyable<batch> && !temporary_index<batch>);
static_assert(std::same_as<std::ranges::range_value_t<batch>, view>);
static_assert(std::same_as<decltype(std::declval<view>().own()), row>);

auto read(auto& db)
{
    using test::require;
    auto tx = require(db.begin_transaction());
    require(refql::create_table<item>(db));
    {
        auto insert = require(refql::prepare_insert<item>(db));
        for (int i = 1; i <= 615; ++i)
            require(insert.execute(item{i, "item " + std::to_string(i), i % 2 ? std::optional{i} : std::nullopt}));
    }

    auto base = refql::select<item>().where(id > 1).order_by(id.ascending()).limit(611).offset(1);
    auto key = require(base.resolve("id"));
    auto name = require(base.resolve("label"));
    auto points = require(base.resolve("score"));
    auto query = require(base.project(points, name, key));
    static_assert(!batchable<decltype(db), decltype(base)>);
    static_assert(!batchable<decltype(db), decltype(base.project(id))>);
    static_assert(std::same_as<decltype(refql::execute_batch(db, query)), refql::result<batch>>);

    auto name_slot = require(query.projection.locate(label));
    auto runtime_slot = require(query.projection.locate(points));
    auto id_slot = require(query.projection.template locate<^^item::id>());
    static_assert(borrows<const row&, decltype(id_slot)> && !borrows<row, decltype(id_slot)>);
    static_assert(borrows<const view&, decltype(id_slot)> && !borrows<view, decltype(id_slot)>);
    static_assert(std::same_as<decltype(std::declval<view>().get(runtime_slot)), refql::result<row::value_type>>);
    CHECK(name_slot.position() == 1 && runtime_slot.position() == 0 && id_slot.position() == 2);

    auto rows = require(refql::execute_batch(db, query));
    CHECK(rows.size() == 611 && !rows.empty());
    int i = 3;
    for (auto v : rows) {
        CHECK(v.size() == 3 && v.values()[0].index() == 2 && v.values()[2].index() == 0);
        CHECK(require(v.get(id_slot)) == i && require(v.get(id)) == i);
        CHECK(require(v.get_ref(name_slot)).get() == "item " + std::to_string(i));
        CHECK(&require(v.get_ref(runtime_slot)).get() == &v.values()[0]);
        CHECK(require(v.get(score)) == (i % 2 ? std::optional{i} : std::nullopt));
        CHECK(require(rows[i - 3].get(id)) == i);
        ++i;
    }
    CHECK(i == 614);
    auto other = require(base.dynamic().project(key, points));
    CHECK(!other.projection.locate(label) && !other.projection.locate(name));
    auto moved = std::move(other);
    CHECK(!refql::execute_batch(db, other));
    auto eager = require(refql::execute(db, moved));
    CHECK(require(eager[0].get(id_slot)) == 3 && !eager[0].get(name_slot));
    CHECK(std::get<2>(require(eager[0].get(runtime_slot))) == 3);
    CHECK(std::get<2>(require(std::move(eager[1]).take(runtime_slot))) == std::nullopt);
    auto reordered = require(refql::execute_batch(db, moved));
    auto first = reordered[0];
    CHECK(require(first.get(id_slot)) == 3 && !first.get_ref(name_slot));
    CHECK(!first.get(name) && !first.get(label));
    CHECK(std::get<2>(require(first.get(runtime_slot))) == 3);

    auto stream = require(refql::stream(db, std::move(query)));
    auto next = require(stream.next());
    require(stream.close());
    CHECK(next && require(next->get_ref(name_slot)).get() == "item 3");
    CHECK(require(std::move(*next).take(name_slot)) == "item 3");
    auto empty = require(refql::execute_batch(db, require(refql::select<item>().where(id < 0).project(key))));
    CHECK(empty.empty() && empty.size() == 0 && empty.begin() == empty.end());
    require(tx.rollback());
    return std::pair{std::move(rows), id_slot};
}

void verify(auto open)
{
    using test::require;
    auto owned = [&] {
        auto [result, slot] = [&] {
            auto db = open();
            return read(db);
        }();
        auto moved = std::move(result);
        CHECK(require(moved[610].get(slot)) == 613);
        return moved[610].own();
    }();
    CHECK(require(owned.get(label)) == "item 613" && require(owned.get(score)) == 613);
}

} // namespace batch_test

#endif // REFQL_TEST_BATCH_H
