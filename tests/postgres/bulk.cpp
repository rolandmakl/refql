#include "check.hpp"
#include "../shared/bulk.hpp"

int main()
{
    using test::require;
    auto db = test::open();

    // Capacity and automatic preference count only parameters actually bound.
    std::array<refql::column_metadata, 33> columns{};
    columns[0].primary_key = columns[0].generated = true;
    refql::table_metadata wide{"wide", columns, 0};
    constexpr auto count = refql::bulk_output::count;
    CHECK(preferred_bulk_insert_size(db, wide, count) == 128);
    CHECK(bulk_insert_limit(db, wide, count) == 2047);
    columns[0].generated = false;
    CHECK(preferred_bulk_insert_size(db, wide, refql::bulk_output::keys) == 124);
    CHECK(bulk_insert_limit(db, wide) == 1985);

    bulk::run(db);
    bulk::boundaries(db, 0);
    auto tx = require(db.begin_transaction());
    require(refql::create_table<bulk::generated>(db));
    require(db.execute(R"(CREATE FUNCTION skip_row() RETURNS trigger LANGUAGE plpgsql
        AS $$ BEGIN RETURN NULL; END $$)"));
    require(db.execute(R"(CREATE TRIGGER skip BEFORE INSERT ON generated
        FOR EACH ROW WHEN (NEW.name = 'skip') EXECUTE FUNCTION skip_row())"));
    const bulk::generated rows[] = {{"skip", -1}, {"ok", -1}, {"skip", -1}};
    CHECK(require(refql::insert_many(db, rows, refql::without_keys)) == 1);
    CHECK(require(refql::list<bulk::generated>(db)).size() == 1);

    require(db.execute("CREATE TEMP TABLE statement_log (n int)"));
    require(db.execute(R"(CREATE FUNCTION record_group() RETURNS trigger LANGUAGE plpgsql
        AS $$ BEGIN INSERT INTO statement_log VALUES (1); RETURN NULL; END $$)"));
    require(db.execute(R"(CREATE TRIGGER mark AFTER INSERT ON generated
        FOR EACH STATEMENT EXECUTE FUNCTION record_group())"));
    std::vector<bulk::generated> more(300);
    more.back().name = "skip";
    CHECK(require(refql::insert_many(db, more, refql::without_keys)) == 299);
    CHECK(require(db.execute("SELECT * FROM statement_log")).row_count() == 3);
    auto counted = require(refql::prepare_insert_many<bulk::generated>(
        db, more.size(), refql::without_keys | refql::batch_size{}));
    CHECK(require(counted.execute(more)) == 299);
    CHECK(require(db.execute("SELECT * FROM statement_log")).row_count() == 4);
    require(tx.rollback());
}
