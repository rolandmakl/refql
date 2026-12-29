#include <refql/relationships.hpp>
#include <refql/reflection/entity.hpp>
#include <refql/pmr.hpp>
#include <refql/query.hpp>
#include <refql/query.hpp>

struct item
{
    [[=refql::primary_key{}]] int id;
};

static_assert(refql::entity_descriptor<item>::key_index == 0);

int main()
{
    std::pmr::monotonic_buffer_resource arena;
    auto row = refql::materialize_pmr(item{42}, arena);
    return row.id != 42;
}
