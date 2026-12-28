#include "../sqlite/check.hpp"
#include "../shared/composite.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    test::require(db.execute("PRAGMA foreign_keys = ON"));
    composite::run(db);
    using namespace composite;
    using test::require;
    require(refql::create_table<membership>(db));
    const auto old = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 5);
    std::array input{key{1, "a"}, key{2, "b"}, key{3, "c"}};
    CHECK(require(refql::find_many<membership>(db, input)).size() == 3);
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 1);
    CHECK(!refql::find_many<membership>(db, input));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, old);
}
