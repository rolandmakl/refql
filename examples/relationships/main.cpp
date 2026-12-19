#include "../catalog.hpp"

using namespace demo;

int main()
{
    return run([](auto& db) {
        populate(db);
        constexpr auto shelves = refql::source<shelf>;
        constexpr auto name = shelves.column<^^shelf::name>();
        auto query = refql::select<book>().left_join(shelves, shelf_id)
            .order_by(id.ascending()).project(title, name);
        auto rows = require(refql::execute(db, query));
        check(rows.size() == 4 && !std::get<1>(rows.back()));
        for (const auto& [book_title, location] : rows)
            std::cout << book_title << " — " << location.value_or("unshelved") << '\n';
    });
}
