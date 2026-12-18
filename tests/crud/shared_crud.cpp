#include "../sqlite/check.hpp"
#include "../shared/crud.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    contract::crud(db);
}
