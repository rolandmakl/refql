#ifndef REFQL_TEST_STREAMING_H
#define REFQL_TEST_STREAMING_H

#include "query.hpp"

namespace contract {

struct label
{
    std::string name;
    int id;
    bool operator==(const label&) const = default;
};

void streaming(auto& db)
{
    using test::require;
    players(db);
    auto base = refql::select<player>().order_by(id.ascending());
    auto mapped = base.project<label>(refql::into<^^label::name>(name), refql::into<^^label::id>(id));
    auto all = require(refql::execute(db, mapped));
    auto cursor = require(refql::stream(db, mapped));
    std::size_t n = 0;
    for (auto& row : cursor) {
        CHECK(row && *row == all.at(n));
        ++n;
    }
    CHECK(n == 4 && !require(cursor.next()));

    auto one = require(refql::stream(db, base.where(id == 2).project(score)));
    auto absent = require(one.next());
    CHECK(absent && !*absent && !require(one.next()));

    auto pair = require(refql::stream(db, base.project(id, name)));
    auto moved = std::move(pair);
    CHECK(!require(pair.next()));
    CHECK((require(moved.next()).value() == std::tuple{1, "Ann"}));
    require(moved.close());
    require(moved.close());

    auto dynamic = [&] {
        auto label = require(base.resolve("full\"name"));
        auto points = require(base.resolve("score"));
        auto query = require(base.dynamic().where(id.in({2, 4})).project(label, points));
        return require(refql::stream(db, query));
    }();
    auto row = require(dynamic.next()).value();
    CHECK(require(row.get(name)) == "Bob" && !require(row.get(score)));
    CHECK(require(require(dynamic.next())->get(score)) == 11);
    CHECK(!require(dynamic.next()) && require(row.get(name)) == "Bob");
}

} // namespace contract

#endif // REFQL_TEST_STREAMING_H
