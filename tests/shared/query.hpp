#ifndef REFQL_TEST_QUERY_H
#define REFQL_TEST_QUERY_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace contract {

struct [[=refql::table{"M10 player"}]] player
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"full\"name"}]] std::string name;
    std::optional<int> score;
    bool operator==(const player&) const = default;
};

constexpr auto id = refql::field<^^player::id>;
constexpr auto name = refql::field<^^player::name>;
constexpr auto score = refql::field<^^player::score>;

void players(auto& db)
{
    using test::require;
    require(refql::create_table<player>(db));
    require(refql::insert(db, player{1, "Ann", 10}));
    require(refql::insert(db, player{2, "Bob", {}}));
    require(refql::insert(db, player{3, "Cat", 25}));
    require(refql::insert(db, player{4, "Dan", 11}));
}

void query(auto& db)
{
    using test::require;
    players(db);
    auto base = refql::select<player>().order_by(score.ascending());
    auto q = base.where(!(name == "Dan") && (score.in({10, 25}) || score.is_null()))
        .limit(2).offset(1);
    auto expected = std::vector<player>{{1, "Ann", 10}, {3, "Cat", 25}};
    CHECK(require(refql::execute(db, q)) == expected);
    auto typed = base.where((score >= 10 && score < 11) || score == 25);
    CHECK(require(refql::execute(db, typed)) == expected);
    CHECK(require(refql::execute(db, typed.dynamic())) == expected);
    CHECK(require(refql::execute(db, base.offset(2))).front().id == 4);
    CHECK(require(refql::execute(db, base.where(score.in({})))).empty());
    CHECK(require(refql::execute(db, base.where(!score.in({})))).size() == 4);
    CHECK(!refql::execute(db, base.limit(-1)));
    auto dynamic = refql::dynamic_select<player>();
    auto points = require(dynamic.resolve("score"));
    auto label = require(dynamic.resolve("full\"name"));
    CHECK(!dynamic.resolve("id; DROP TABLE users"));
    CHECK(!points.equal("10"));
    dynamic.where(require(points.in({25, 10}))).order_by(label.ascending());
    CHECK(require(refql::execute(db, dynamic)) == expected);
    dynamic.where(require(label.equal("Ann' OR 1=1 --")));
    CHECK(require(refql::execute(db, dynamic)).empty());
}

} // namespace contract

#endif // REFQL_TEST_QUERY_H
