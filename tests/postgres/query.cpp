#include "check.hpp"
#include "../shared/query.hpp"

int main()
{
    auto db = test::open();
    auto tx = test::require(db.begin_transaction());
    contract::query(db);
    auto large = refql::select<contract::player>().where(contract::id.in(std::vector<int>(65536, 1)));
    CHECK(!refql::execute(db, large));
    CHECK(db.execute("SELECT 1"));
}
