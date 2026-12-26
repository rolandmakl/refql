#include "check.hpp"
#include "../shared/relations.hpp"

int main()
{
    auto db = test::open();
    relations::run(db, true);
}
