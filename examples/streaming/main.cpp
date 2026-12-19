#include "../catalog.hpp"

using namespace demo;

int main()
{
    return run([](auto& db) {
        populate(db);
        auto query = refql::select<book>().order_by(id.ascending()).project(title);
        auto rows = require(refql::stream(db, query));
        auto first = require(rows.next()).value();
        require(rows.close()); // Returns the PostgreSQL session to the caller.
        check(first == "The Odyssey");

        auto all = require(refql::stream(db, query));
        int count = 0;
        for (auto& result : all) {
            std::cout << require(std::move(result)) << '\n';
            ++count;
        }
        check(count == 4);
    });
}
