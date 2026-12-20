#include "../sqlite/check.hpp"
#include "../shared/changes.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    changes::run(db);
    test::require(refql::create_table<changes::item>(db));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 2);
    CHECK(!refql::prepare_update_many<changes::item>(db, 3));
    CHECK(refql::prepare_erase_many<changes::item>(db, 3));
}
