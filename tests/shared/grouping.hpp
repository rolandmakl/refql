#ifndef REFQL_TEST_GROUPING_H
#define REFQL_TEST_GROUPING_H

#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <refql/tag.hpp>

namespace contract {

struct employee
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^employee::id}]] std::optional<int> manager;
    std::string name;
};

constexpr auto parent = refql::source<employee, refql::tag<>>;
constexpr auto child = refql::source<employee, refql::tag<>>;
constexpr auto boss = parent.column<^^employee::id>();
constexpr auto member = child.column<^^employee::id>();
constexpr auto owner = child.column<^^employee::manager>();
constexpr auto label = parent.column<^^employee::name>();
constexpr auto joined = refql::select(parent).left_join(child, owner);

void grouping(auto& db)
{
    using test::require;
    require(refql::create_table<employee>(db));
    require(refql::insert(db, employee{1, {}, "Ann"}));
    require(refql::insert(db, employee{2, 1, "Bob"}));
    require(refql::insert(db, employee{3, 1, "Cat"}));
    require(refql::insert(db, employee{4, 2, "Dan"}));

    auto inner = refql::select(parent).inner_join(child, owner)
        .where(boss == 1).order_by(member.descending()).project(member);
    CHECK((require(refql::execute(db, inner)) == std::vector<int>{3, 2}));
    auto outer = joined.order_by(boss.ascending(), member.ascending()).project(member);
    CHECK((require(refql::execute(db, outer)) == std::vector<std::optional<int>>{2, 3, 4, {}, {}}));
    auto names = joined.order_by(boss.ascending(), member.ascending()).project(child.column<^^employee::name>());
    std::vector<std::optional<std::string>> children;
    require(refql::for_each_view(db, names, [&](const std::optional<std::string_view>& name) {
        children.push_back(refql::own(name));
    }));
    CHECK((children == std::vector<std::optional<std::string>>{"Bob", "Cat", "Dan", {}, {}}));
    auto grouped = joined.where(boss > 0).group_by(boss, label)
        .having(refql::count(member) >= 1 && refql::sum(member) > 3)
        .order_by(refql::count(member).descending()).limit(1).offset(1)
        .project(label, refql::count(), refql::sum(member), refql::avg(member),
                 refql::min(member), refql::max(member));
    auto rows = require(refql::execute(db, grouped));
    CHECK(rows.size() == 1);
    CHECK((rows[0] == std::tuple{"Bob", 1, 4, 4.0, 4, 4}));
    auto prepared = require(refql::prepare_select(db, grouped));
    CHECK(require(prepared.execute(grouped)) == rows);
    int visits = 0;
    require(prepared.for_each_view(grouped, [&](const auto& summary) {
        CHECK(refql::own(summary) == rows.at(visits++));
    }));
    CHECK(visits == 1);
    auto next = joined.where(boss > 0).group_by(boss, label)
        .having(refql::count(member) >= 1 && refql::sum(member) > 4)
        .order_by(refql::count(member).descending()).limit(2).offset(0)
        .project(label, refql::count(), refql::sum(member), refql::avg(member),
                 refql::min(member), refql::max(member));
    CHECK(require(prepared.execute(next)) == require(refql::execute(db, next)));
    auto stream = require(prepared.stream(grouped));
    CHECK(require(stream.next()) == rows[0]);
    require(stream.close());
    auto cursor = require(refql::stream(db, grouped));
    CHECK(require(cursor.next()) == rows[0]);
    CHECK(!require(cursor.next()));

    auto key = require(joined.resolve(parent, "id"));
    auto child_key = require(joined.resolve(child, "id"));
    auto selected = require(joined.order_by(boss.ascending(), member.ascending()).dynamic()
                                 .project(child_key, key));
    auto member_slot = require(selected.projection.locate(member));
    auto boss_slot = require(selected.projection.locate(boss));
    auto grouped_columns = require(refql::prepare_select(db, selected));
    auto prepared_batch = require(grouped_columns.execute_batch(selected));
    CHECK(!require(prepared_batch[4].get(member_slot)));
    CHECK(!grouped_columns.execute_batch(require(joined.order_by(boss.ascending(), member.ascending())
                                                    .dynamic().project(key, child_key))));
    auto batch = require(refql::execute_batch(db, selected));
    static_assert(std::same_as<decltype(batch[0].get(member_slot)), refql::result<std::optional<int>>>);
    CHECK(batch.size() == 5 && require(batch[0].get(member_slot)) == 2);
    CHECK(require(batch[0].get(boss_slot)) == 1 && !require(batch[4].get(member)));
    CHECK(require(batch[4].get(boss)) == 4 && !require(batch[4].own().get(member_slot)));
    auto runtime = require(joined.dynamic().group_by(key)).order_by(key.ascending())
        .project(refql::group_keys, refql::count(member), refql::sum(member));
    auto summaries = require(refql::execute(db, runtime));
    CHECK(summaries.size() == 4);
    CHECK(require(std::get<0>(summaries[0]).get(boss)) == 1);
    CHECK(std::get<1>(summaries[0]) == 2 && std::get<2>(summaries[0]) == 5);
    CHECK(std::get<1>(summaries[2]) == 0 && !std::get<2>(summaries[2]));
    auto dynamic = require(refql::stream(db, runtime));
    CHECK(std::get<1>(require(dynamic.next()).value()) == 2);
}

} // namespace contract

#endif // REFQL_TEST_GROUPING_H
