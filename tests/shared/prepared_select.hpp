#ifndef REFQL_TEST_PREPARED_SELECT_H
#define REFQL_TEST_PREPARED_SELECT_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace prepared_test {

struct record
{
    [[=refql::primary_key{}]] int id;
    std::string name;
    std::optional<int> score;
    bool operator==(const record&) const = default;
};

constexpr auto id = refql::field<^^record::id>;
constexpr auto name = refql::field<^^record::name>;
constexpr auto score = refql::field<^^record::score>;

template<class P, class Q>
concept accepts = requires(P& p, const Q& q) { p.execute(q); };

template<class P, class Q>
concept batchable = requires(P& p, const Q& q) { p.execute_batch(q); };

auto page(int lower, std::string_view exclude, int count = 3)
{
    return refql::select<record>().where(id > lower && name != exclude)
        .order_by(id.ascending()).limit(count);
}

void setup(auto& db)
{
    using test::require;
    require(refql::create_table<record>(db));
    const record input[] = {{1, "Ann", {}}, {2, "Bob", 10}, {3, "Cat", 25}, {4, "Dan", 10}};
    require(refql::insert_many(db, input));
}

void fixed(auto& db)
{
    using test::require;
    auto q = page(1, "Bob");
    auto original = require(refql::prepare_select(db, page(9, "temporary", 0)));
    static_assert(!std::copy_constructible<decltype(original)>);
    auto handle = std::move(original);
    static_assert(!accepts<decltype(handle), decltype(q.project(id))>);
    static_assert(!accepts<decltype(handle), decltype(q.where(id < 7))>);
    static_assert(!batchable<decltype(handle), decltype(q)>);
    static_assert(std::same_as<decltype(handle.execute(q)), refql::result<std::vector<record>>>);
    CHECK(!original.execute(q));
    CHECK(!refql::prepare_select(db, page(1, "x", -1)));
    CHECK(!handle.execute(page(1, "Bob", -1)));
    CHECK(require(handle.execute(q)) == require(refql::execute(db, q)));
    CHECK(require(handle.execute(page(0, "Ann", 1))).front().id == 2);
    CHECK(require(handle.execute(page(0, "' OR 1=1 --", 4))).size() == 4);
    CHECK(require(handle.execute(page(9, ""))).empty());

    auto scalar = q.project(score);
    auto selected = require(refql::prepare_select(db, scalar));
    CHECK(require(selected.execute(page(0, "", 1).project(score))).front() == std::nullopt);
    auto tuple = q.project(id, name);
    auto tuples = require(refql::prepare_select(db, tuple));
    CHECK(require(tuples.execute(tuple)) == require(refql::execute(db, tuple)));
    struct summary { std::string name; int id; bool operator==(const summary&) const = default; };
    auto named = q.template project<summary>();
    auto names = require(refql::prepare_select(db, named));
    CHECK(require(names.execute(named)) == require(refql::execute(db, named)));
    auto all = refql::select<record>().project(refql::count());
    auto counts = require(refql::prepare_select(db, all));
    CHECK(require(counts.execute(all)).front() == 4);

    auto rows = require(handle.stream(page(0, "Bob")));
    CHECK(!handle.execute(q) && !handle.stream(q));
    auto moved = std::move(rows);
    CHECK(require(moved.next())->id == 1);
    require(moved.close());
    require(moved.close());
    {
        auto abandoned = require(handle.stream(q));
        CHECK(require(abandoned.next())->id == 3);
    }
    auto exhausted = require(handle.stream(q));
    CHECK(require(exhausted.next())->id == 3 && require(exhausted.next())->id == 4);
    CHECK(!require(exhausted.next()));
    CHECK(require(handle.execute(q)).size() == 2);

    auto detached = [&] {
        auto short_lived = require(refql::prepare_select(db, q));
        return require(short_lived.stream(page(2, "Cat")));
    }();
    CHECK(require(detached.next())->name == "Dan");
    require(detached.close());
}

void dynamic(auto& db)
{
    using test::require;
    auto range = [](std::initializer_list<int> values) {
        return refql::select<record>().where(id.in(values)).order_by(id.ascending()).limit(2);
    };
    auto handle = require(refql::prepare_select(db, range({1, 2})));
    auto q = range({2, 4});
    CHECK(require(handle.execute(q)) == require(refql::execute(db, q)));
    CHECK(!handle.execute(range({1})) && !handle.stream(range({})));
    CHECK(!handle.execute(range({1, 2, 3})));
    CHECK(!handle.execute(range({1, 2}).offset(1)));
    CHECK(!handle.execute(refql::select<record>().where(id.in({1, 2})).order_by(id.descending()).limit(2)));
    CHECK(!handle.execute(refql::select<record>().where(score.in({1, 2})).order_by(id.ascending()).limit(2)));
    CHECK(!handle.execute(refql::select<record>().where(id.in({1, 2})).order_by(id.ascending())));
    CHECK(require(handle.execute(range({3, 4}).limit(1))).front().id == 3);
    auto empty = require(refql::prepare_select(db, range({})));
    CHECK(require(empty.execute(range({}))).empty() && !empty.execute(q));

    auto condition = require(refql::prepare_select(db, refql::select<record>().where(id > 0).dynamic()));
    CHECK(!condition.execute(refql::select<record>().where(id < 0).dynamic()));
    CHECK(!condition.execute(refql::select<record>().where(score.is_null()).dynamic()));
    auto left = refql::select<record>().where(id > 0 && score > 1).dynamic();
    auto boolean = require(refql::prepare_select(db, left));
    CHECK(!boolean.execute(refql::select<record>().where(id > 0 || score > 1).dynamic()));
    CHECK(require(condition.execute(refql::select<record>().where(id > 2).dynamic())).size() == 2);

    auto key = require(q.resolve("id"));
    auto label = require(q.resolve("name"));
    auto points = require(q.resolve("score"));
    auto columns = require(q.project(key, label));
    auto output = require(refql::prepare_select(db, require(range({3, 4}).project(key, label))));
    CHECK(!output.execute(require(q.project(label, key))));
    CHECK(!output.execute_batch(require(q.project(key, points))));
    CHECK(!output.stream(require(q.project(key))));
    auto slot = require(columns.projection.locate(name));
    CHECK(require(require(output.execute(columns)).front().get(slot)) == "Bob");
    auto batch = require(output.execute_batch(columns));
    CHECK(batch.size() == 2 && require(batch[1].get(slot)) == "Dan");
    auto cursor = require(output.stream(std::move(columns)));
    CHECK(!output.execute_batch(require(q.project(key, label))));
    CHECK(require(require(cursor.next())->get(slot)) == "Bob");
    require(cursor.close());
    CHECK(require(output.execute_batch(require(q.project(key, label)))).size() == 2);

    auto invalid_group = require(q.group_by(points)).project(refql::group_keys, refql::count());
    CHECK(!refql::prepare_select(db, invalid_group)); // id ordering is not grouped
    auto grouped = [&](auto field, int minimum) {
        auto base = refql::select<record>().where(id.in({2, 4}));
        return require(base.group_by(field)).having(refql::count() >= minimum)
            .order_by(field.ascending()).project(refql::group_keys, refql::count());
    };
    auto groups = require(refql::prepare_select(db, grouped(points, 1)));
    CHECK(!groups.execute(grouped(key, 1)));
    auto source = refql::select<record>().where(id.in({2, 4}));
    auto grouped_key = require(source.group_by(points));
    auto having = [&](auto predicate) {
        return grouped_key.having(predicate).project(refql::group_keys, refql::count());
    };
    auto by_score = require(refql::prepare_select(db, having(require(points.equal(10)))));
    CHECK(!by_score.execute(having(require(points.equal(10)) || require(points.equal(25)))));
    CHECK(require(by_score.execute(having(require(points.equal(10))))).size() == 1);
    auto totals = require(groups.execute(grouped(points, 2)));
    CHECK(totals.size() == 1 && std::get<1>(totals.front()) == 2);
    CHECK(require(groups.execute(grouped(points, 3))).empty());
}

void run(auto& db)
{
    auto tx = test::require(db.begin_transaction());
    setup(db);
    fixed(db);
    dynamic(db);
    test::require(tx.rollback());
}

} // namespace prepared_test

#endif // REFQL_TEST_PREPARED_SELECT_H
