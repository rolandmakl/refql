#include "check.hpp"
#include "../shared/bulk.hpp"

int main()
{
    auto db = test::open();
    bulk::run(db);
    auto tx = test::require(db.begin_transaction());
    test::require(refql::create_table<bulk::generated>(db));
    test::require(db.execute(R"(CREATE FUNCTION skip_row() RETURNS trigger LANGUAGE plpgsql
        AS $$ BEGIN RETURN NULL; END $$)"));
    test::require(db.execute(R"(CREATE TRIGGER skip BEFORE INSERT ON generated
        FOR EACH ROW WHEN (NEW.name = 'skip') EXECUTE FUNCTION skip_row())"));
    const bulk::generated rows[] = {{"skip", -1}, {"ok", -1}, {"skip", -1}};
    CHECK(test::require(refql::insert_many_without_keys(db, rows)) == 1);
    CHECK(test::require(refql::list<bulk::generated>(db)).size() == 1);
    test::require(tx.rollback());
}
