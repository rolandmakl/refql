#include "../sqlite/check.hpp"
#include "../shared/analytics.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    analytics::run(db);
}
