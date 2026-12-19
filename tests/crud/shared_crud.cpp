#include "../sqlite/check.hpp"
#include "../shared/crud.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    contract::crud(db);
    auto put = test::require(refql::prepare_insert<contract::lookup>(db));
    CHECK(!put.execute({"alpha", 8}));
    CHECK(test::require(put.execute({"delta", 9})) == "delta");
    CHECK(!db.close());
}
