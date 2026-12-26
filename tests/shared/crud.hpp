#ifndef REFQL_TEST_CRUD_H
#define REFQL_TEST_CRUD_H

#include <refql/crud.hpp>

namespace contract {

struct [[=refql::table{"M10 order"}]] product
{
    [[=refql::unique{}]] std::string name;
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::column{"in\"stock"}]] std::optional<bool> available;
};

struct ticket
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

struct lookup
{
    [[=refql::primary_key{}]] std::string key;
    int value;
};

void crud(auto& db)
{
    using test::require;
    require(refql::create_table<product>(db));
    require(refql::create_table<ticket>(db));
    require(refql::create_table<lookup>(db));
    auto report = require(refql::validate_schema<product, ticket, lookup>(db));
    CHECK(report.valid());
    CHECK(require(refql::insert(db, ticket{99})) == 1);
    product item{"x' OR 1=1 --", -10, false};
    auto id = require(refql::insert(db, item));
    CHECK(item.id == -10 && id == 1);
    auto found = require(refql::find<product>(db, id));
    CHECK(found && found->name == item.name && found->available == false);
    found->available.reset();
    CHECK(require(refql::update(db, *found)) == 1);
    auto rows = require(refql::list<product>(db));
    CHECK(rows.size() == 1 && !rows[0].available);
    CHECK(require(refql::erase<product>(db, id)) == 1);
    CHECK(!require(refql::find<product>(db, id)));
    CHECK(require(refql::update(db, *found)) == 0);
    CHECK(require(refql::erase<product>(db, id)) == 0);
    CHECK(require(refql::insert(db, lookup{"alpha", 7})) == "alpha");
    CHECK(require(refql::find<lookup>(db, "alpha"))->value == 7);

    auto add = require(refql::prepare_insert<product>(db));
    static_assert(!std::copy_constructible<decltype(add)>);
    auto insert = std::move(add);
    auto find = require(refql::prepare_find<product>(db));
    auto list = require(refql::prepare_list<product>(db));
    auto update = require(refql::prepare_update<product>(db));
    auto erase = require(refql::prepare_erase<product>(db));
    CHECK(require(list.execute()).empty());
    const auto first = require(insert.execute(item));
    item.name = "second";
    item.available.reset();
    const auto second = require(insert.execute(item));
    CHECK(first != second && item.id == -10);
    CHECK(require(find.execute(first))->available == false);
    CHECK(!require(find.execute(second))->available);
    CHECK(require(list.execute()).size() == 2);
    item.id = second;
    item.available = true;
    CHECK(require(update.execute(item)) == 1);
    CHECK(require(find.execute(second))->available == true);
    CHECK(require(erase.execute(second)) == 1 && require(erase.execute(second)) == 0);
    CHECK(!require(find.execute(second)) && require(update.execute(item)) == 0);
    CHECK(require(list.execute()).size() == 1);
    auto issue = require(refql::prepare_insert<ticket>(db));
    CHECK(require(issue.execute(ticket{})) == 2);
    auto put = require(refql::prepare_insert<lookup>(db));
    CHECK(require(put.execute(lookup{"beta", 3})) == "beta");
    CHECK(require(put.execute(lookup{"gamma", 4})) == "gamma");
}

} // namespace contract

#endif // REFQL_TEST_CRUD_H
