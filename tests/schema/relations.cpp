#include "../sqlite/check.hpp"
#include "../shared/relations.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    relations::run(db, false);
}
