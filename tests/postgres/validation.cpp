#include "check.hpp"
#include "../schema/relations.hpp"
#include "../shared/indexes.hpp"

using namespace fixtures;
using test::require;
using issue = refql::schema_issue_kind;

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    index_tests::directional(db, refql::postgres::schema_sql<index_tests::directional_entry>(), true);
    index_tests::run(db, refql::postgres::schema_sql<index_tests::indexed_entry>());
    CHECK(require(refql::validate_table<group>(db)).issues.front().kind == issue::missing_table);
    require(refql::create_table<group>(db));
    require(refql::create_table<membership>(db));
    require(db.execute("CREATE TEMP TABLE membership(unrelated text)"));
    CHECK((require(refql::validate_schema<group, membership>(db)).valid()));
    require(db.execute(R"(INSERT INTO public."group""s" VALUES(1, 'one', 5))"));
    require(db.execute("INSERT INTO public.membership VALUES(2, 1, 'one')"));
    require(db.execute(R"(UPDATE public."group""s" SET code = 'two')"));
    auto rows = require(db.execute("SELECT sponsor FROM public.membership"));
    CHECK(require(refql::postgres::read_value<std::string>(require(rows.row(0)), 0)) == "two");

    require(db.execute("ALTER TABLE public.membership ADD notes text"));
    require(db.execute("CREATE INDEX ON public.membership (notes)"));
    auto report = require(refql::validate_table<membership>(db));
    CHECK(report.issues.size() == 2);
    CHECK(require(refql::validate_table<membership>(db, refql::validation_mode::compatible)).valid());
    require(db.execute("ALTER TABLE public.membership DROP COLUMN owner, ADD owner bigint"));
    require(db.execute("CREATE INDEX ON public.membership (id) WHERE id > 0"));
    report = require(refql::validate_table<membership>(db));
    for (auto kind : {issue::missing_index, issue::type_mismatch, issue::nullability_mismatch,
                      issue::foreign_key_mismatch, issue::unsupported_definition})
        CHECK(std::ranges::contains(report.issues, kind, &refql::schema_issue::kind));
    auto broken = db.execute("INSERT INTO public.membership(id, sponsor) VALUES(3, 'missing')");
    CHECK(!broken && broken.error().sqlstate == "23503");
    CHECK(!refql::validate_table<group>(db));
    require(tx.rollback());
}
