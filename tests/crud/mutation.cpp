#include "../sqlite/check.hpp"
#include "../shared/mutation.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    mutation_tests::run(db);
    using namespace mutation_tests;
    test::require(refql::create_table<item>(db));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 2);
    auto change = refql::update<item>().set(name, "new").where(id.in({1, 2}));
    auto limited = refql::execute(db, change);
    CHECK(!limited && limited.error().code == SQLITE_TOOBIG);
    CHECK(!refql::prepare_update(db, change));
    CHECK(test::require(refql::execute(db, refql::update<item>().set(name, "new").where(id == 1))) == 0);
}
