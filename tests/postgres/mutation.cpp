#include "check.hpp"
#include "../shared/mutation.hpp"

int main()
{
    auto db = test::open();
    mutation_tests::run(db);
}
