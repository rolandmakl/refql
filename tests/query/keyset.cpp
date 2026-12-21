#include "../sqlite/check.hpp"
#include "../shared/keyset.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    keyset_tests::run(db);
}
