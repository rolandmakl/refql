#include "check.hpp"
#include "../shared/crud.hpp"

int main()
{
    auto db = test::open();
    auto tx = test::require(db.begin_transaction());
    contract::crud(db);
    auto duplicate = refql::insert(db, contract::lookup{"alpha", 8});
    CHECK(!duplicate && duplicate.error().sqlstate == "23505");
}
