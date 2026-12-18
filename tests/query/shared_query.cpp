#include "../sqlite/check.hpp"
#include "../shared/query.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    contract::query(db);
}
