#include "../sqlite/check.hpp"
#include "../shared/views.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    view_tests::run(db);
    {
        auto stmt = test::require(db.prepare("SELECT 'hello' || char(0) || 'x', X'00FF'"));
        auto row = test::next(stmt);
        auto text = test::require(read_view_value<std::string>(row, 0));
        auto blob = test::require(read_view_value<view_tests::bytes>(row, 1));
        CHECK(text.size() == 7 && text[5] == '\0' && text.data() == test::require(row.text(0)).data());
        CHECK(blob.size() == 2 && blob.data() == test::require(row.blob(1)).data());
    }
    test::require(db.execute("CREATE TABLE broken_view(name INTEGER)"));
    test::require(db.execute("INSERT INTO broken_view VALUES (42)"));
    view_tests::invalid(db);
    test::require(db.execute("UPDATE broken_view SET name = NULL"));
    view_tests::invalid(db);
}
