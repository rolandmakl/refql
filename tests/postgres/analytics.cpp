#include "check.hpp"
#include "../shared/analytics.hpp"

int main()
{
    auto db = test::open();
    analytics::run(db);
}
