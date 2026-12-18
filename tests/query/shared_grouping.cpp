#include "../sqlite/check.hpp"
#include "../shared/grouping.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    contract::grouping(db);
}
