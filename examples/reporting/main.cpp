#include "../catalog.hpp"

using namespace demo;

int main()
{
    return run([](auto& db) {
        populate(db);
        auto query = refql::select<book>().where(shelf_id.is_not_null())
            .group_by(shelf_id).having(refql::count() > 1)
            .order_by(refql::count().descending()).project(shelf_id, refql::count());
        auto rows = require(refql::execute(db, query));
        check(rows.size() == 1);
        auto [number, books] = rows.front();
        check(number == 1 && books == 2);
        std::cout << "Shelf " << number.value() << " holds " << books << " books\n";
    });
}
