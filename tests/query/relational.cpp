#include "../sqlite/check.hpp"
#include "../shared/relational.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    relational::run(db);
}
