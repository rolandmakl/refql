#include <refql/reflection/entity.hpp>
#include <refql/query.hpp>
#include <refql/query.hpp>

struct item
{
    [[=refql::primary_key{}]] int id;
};

static_assert(refql::entity_descriptor<item>::key_index == 0);

int main() {}
