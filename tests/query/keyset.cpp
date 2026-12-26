#include "../sqlite/check.hpp"
#include "../shared/keyset.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    keyset_tests::run(db);
    using namespace keyset_tests;
    test::require(refql::create_table<ticket>(db));
    auto seek = refql::select<ticket>().order_by(priority.descending()).keyset()
        .after(ticket{4, 3, {}, {}}).limit(10);
    auto render = [&] {
        auto stmt = test::require(refql::sqlite::prepare_select_handle(db, seek.description()));
        return std::string(sqlite3_sql(stmt.handle()));
    };
    CHECK(render().contains(" UNION ALL SELECT "));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_COMPOUND_SELECT, 2);
    CHECK(!render().contains("UNION"));
}
