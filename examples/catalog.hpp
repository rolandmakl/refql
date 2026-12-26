#ifndef REFQL_EXAMPLE_CATALOG_H
#define REFQL_EXAMPLE_CATALOG_H

#include "common.hpp"
#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace demo {

struct [[=refql::table{"demo_shelves"}]] shelf
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

struct [[=refql::table{"demo_books"}]] book
{
    [[=refql::primary_key{}]] int id;
    std::string title;
    [[=refql::foreign_key{^^shelf::id}]] std::optional<int> shelf_id;
};

constexpr auto id = refql::field<^^book::id>;
constexpr auto title = refql::field<^^book::title>;
constexpr auto shelf_id = refql::field<^^book::shelf_id>;

void populate(auto& db)
{
    require(refql::create_table<shelf>(db));
    require(refql::create_table<book>(db));
    require(refql::insert(db, shelf{1, "Poetry"}));
    require(refql::insert(db, shelf{2, "Fiction"}));
    require(refql::insert(db, book{1, "The Odyssey", 1}));
    require(refql::insert(db, book{2, "The Iliad", 1}));
    require(refql::insert(db, book{3, "The Trial", 2}));
    require(refql::insert(db, book{4, "Essays", std::nullopt}));
}

} // namespace demo

#endif // REFQL_EXAMPLE_CATALOG_H
