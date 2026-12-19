#include "../catalog.hpp"
#include <refql/sqlite.hpp>

using namespace demo;

int main()
{
    return run([](refql::postgres::connection& server) {
        auto local = require(refql::sqlite::connection::open(":memory:"));
        populate(local);
        populate(server);
        auto query = refql::select<book>().where(shelf_id == 1)
            .order_by(id.ascending()).project(title);
        auto titles = require(refql::execute(local, query));
        check(titles.size() == 2 && titles == require(refql::execute(server, query)));
        std::cout << titles.size() << " matching titles on both backends\n";
    });
}
