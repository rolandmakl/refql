#include "check.hpp"
#include "../shared/relational.hpp"

struct p8_drift
{
    [[=refql::primary_key{}]] int id;
    double amount;
};

int main()
{
    auto db = test::open();
    relational::run(db);

    // PostgreSQL would round a double parameter to fit an integer column.
    // The inferred parameter type must be checked before either write.
    using test::require;
    auto tx = require(db.begin_transaction());
    require(db.execute("CREATE TABLE public.p8_drift(id integer PRIMARY KEY, amount integer)"));
    auto command = refql::insert(p8_drift{1, 1.75});
    CHECK(!refql::execute(db, command));
    CHECK(!refql::execute(db, command.returning(refql::field<^^p8_drift::id>)));
    CHECK(!require(db.execute("SELECT id FROM public.p8_drift")).row_count());
    require(tx.rollback());
}
