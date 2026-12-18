#include "../sqlite/check.hpp"
#include "../shared/streaming.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    contract::streaming(db);
}
