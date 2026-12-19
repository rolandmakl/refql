#include "check.hpp"
#include "../shared/crud.hpp"

int main()
{
    auto db = test::open();
    auto tx = test::require(db.begin_transaction());
    contract::crud(db);
    auto insert = test::require(refql::prepare_insert<contract::lookup>(db));
    CHECK(!insert.execute({std::string("invalid\0key", 11), 8}));
    CHECK(test::require(insert.execute({"valid", 8})) == "valid");
    test::require(db.execute("SAVEPOINT duplicate_check"));
    auto failure = insert.execute({"alpha", 8});
    CHECK(!failure && failure.error().sqlstate == "23505");
    test::require(db.execute("ROLLBACK TO duplicate_check"));
    CHECK(test::require(insert.execute({"recovered", 9})) == "recovered");
    auto duplicate = refql::insert(db, contract::lookup{"alpha", 8});
    CHECK(!duplicate && duplicate.error().sqlstate == "23505");
}
