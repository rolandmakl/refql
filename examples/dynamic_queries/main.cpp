#include "../catalog.hpp"

using namespace demo;

auto search(std::optional<int> shelf_number, std::string_view sort_by)
{
    auto query = refql::dynamic_select<book>();
    if (shelf_number)
        query.where(shelf_id == *shelf_number);
    auto sort = require(query.resolve(sort_by));
    query.order_by(sort.ascending());
    return query;
}

int main()
{
    return run([](auto& db) {
        populate(db);
        auto rows = require(refql::execute(db, search(1, "id")));
        check(rows.size() == 2 && rows.front().id == 1);
        for (const auto& row : rows)
            std::cout << row.title << '\n';
    });
}
