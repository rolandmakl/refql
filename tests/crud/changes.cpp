#include "../sqlite/check.hpp"
#include "../shared/changes.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    changes::run(db);
    test::require(db.execute("CREATE TABLE token(key TEXT PRIMARY KEY COLLATE NOCASE)"));
    test::require(db.execute("INSERT INTO token VALUES ('Key')"));
    const std::string aliases[] = {"KEY", "missing", "key"};
    auto matches = test::require(refql::find_many<changes::token>(db, aliases));
    CHECK(matches[0]->key == "Key" && !matches[1] && matches[2]->key == "Key");
    test::require(refql::create_table<changes::item>(db));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 2);
    CHECK(!refql::prepare_update_many<changes::item>(db, 3));
    const int keys[] = {1, 2, 3, 4, 5};
    CHECK(test::require(refql::find_many<changes::item>(db, keys)).size() == 5);
    CHECK(refql::prepare_erase_many<changes::item>(db, 3));
}
