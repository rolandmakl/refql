#include "check.hpp"
#include "../shared/relational.hpp"

int main()
{
    auto db = test::open();
    relational::run(db);
}
