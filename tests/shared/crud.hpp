#pragma once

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
}

} // namespace contract
