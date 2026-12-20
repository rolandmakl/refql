#include "check.hpp"
#include "../shared/prepared_select.hpp"

int main()
{
    using test::require;
    using namespace prepared_test;
    auto db = test::open();
    run(db);
    auto q = page(0, "");
    auto missing = refql::prepare_select(db, q);
    CHECK(!missing && missing.error().sqlstate == "42P01");
    auto active = [&] {
        auto tx = require(db.begin_transaction());
        setup(db);
        auto handle = require(refql::prepare_select(db, q));
        CHECK(!handle.execute(page(0, std::string_view("a\0b", 3))));
        CHECK(!handle.stream(page(0, std::string_view("a\0b", 3))));
        require(db.execute("SAVEPOINT drop_record"));
        require(db.execute("DROP TABLE public.record"));
        auto failed = require(handle.stream(q));
        auto late_error = failed.close();
        CHECK(!late_error && late_error.error().sqlstate == "42P01");
        require(db.execute("ROLLBACK TO drop_record"));
        CHECK(require(handle.execute(q)).size() == 3);
        return require(handle.stream(q));
    }();
    CHECK(!db.execute("SELECT 1"));
    CHECK(require(active.next())->id == 1);
    require(active.close());
    CHECK(require(db.execute("SELECT * FROM pg_prepared_statements WHERE name LIKE 'refql_%'")).row_count() == 0);
    require(db.close());
}
