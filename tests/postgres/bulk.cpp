#include "check.hpp"
#include "../shared/bulk.hpp"

int main()
{
    auto db = test::open();
    bulk::run(db);
}
