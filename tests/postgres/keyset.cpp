#include "check.hpp"
#include "../shared/keyset.hpp"

int main()
{
    auto db = test::open();
    keyset_tests::run(db);
}
