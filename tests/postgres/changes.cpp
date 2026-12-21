#include "check.hpp"
#include "../shared/changes.hpp"

struct plan_probe
{
    [[=refql::primary_key{}]] int id;
    bool prepared;
};

void check_dispatch(auto& db)
{
    using test::require;
    auto tx = require(db.begin_transaction());
    // Observe named statements during execution, before temporary plans close.
    require(db.execute(R"(CREATE VIEW public.plan_probe AS SELECT 1 AS id, EXISTS (
        SELECT FROM pg_prepared_statements WHERE name LIKE 'refql_%') AS prepared)"));
    const int keys[]{1, 2, 1};
    auto direct = require(refql::find_many<plan_probe>(db, keys, refql::batch_size{3}));
    CHECK(!direct[0]->prepared && !direct[1] && !direct[2]->prepared);
    auto split = require(refql::find_many<plan_probe>(db, keys, refql::batch_size{2}));
    CHECK(split[0]->prepared && !split[1] && split[2]->prepared);
    {
        auto prepared = require(refql::prepare_find_many<plan_probe>(db, 3));
        CHECK(require(prepared.execute(keys))[0]->prepared);
    }
    require(db.execute("DROP VIEW public.plan_probe"));
    require(refql::create_table<plan_probe>(db));
    require(db.execute("INSERT INTO plan_probe VALUES (1, false), (2, false)"));
    require(db.execute(R"(CREATE FUNCTION public.check_direct() RETURNS trigger LANGUAGE plpgsql AS $$
        BEGIN
            IF EXISTS (SELECT FROM pg_prepared_statements WHERE name LIKE 'refql_%') THEN
                RAISE EXCEPTION 'unexpected named statement';
            END IF;
            RETURN NULL;
        END $$)"));
    require(db.execute("CREATE TRIGGER check_direct AFTER UPDATE OR DELETE ON public.plan_probe "
                       "FOR EACH STATEMENT EXECUTE FUNCTION public.check_direct()"));
    const plan_probe edits[]{{1, true}, {2, true}};
    CHECK(require(refql::update_many(db, edits)) == 2);
    CHECK(require(refql::find<plan_probe>(db, 2))->prepared);
    CHECK(!refql::erase_many<plan_probe>(db, keys));
    CHECK(require(refql::erase_many<plan_probe>(db, std::span(keys).first(2))) == 2);
    require(tx.rollback());
}

int main()
{
    auto db = test::open();
    check_dispatch(db);
    changes::run(db);
    auto table = refql::entity_descriptor<changes::item>::metadata;
    const auto edits = bulk_change_limits(db, table, refql::crud_operation::update);
    const auto deletes = bulk_change_limits(db, table, refql::crud_operation::erase);
    CHECK(edits.maximum == 21845 && edits.preferred == 512);
    CHECK(deletes.maximum == 65535 && deletes.preferred == 512);
}
