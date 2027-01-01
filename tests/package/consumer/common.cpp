#include <refql/relationships.hpp>
#include <refql/reflection/entity.hpp>
#include <refql/reflection/expression.hpp>
#include <refql/pmr.hpp>
#include <refql/query.hpp>
#include <refql/query.hpp>

struct item
{
    [[=refql::primary_key{}]] int id;
};

static_assert(refql::entity_descriptor<item>::key_index == 0);

constexpr auto formula = refql::describe_expression<item, [] { return refql::field<^^item::id> + 1; }>();
static_assert(formula.size() == 3);

int main()
{
    std::pmr::monotonic_buffer_resource arena;
    auto row = refql::pmr::materialize(item{42}, arena);
    return row.id != 42;
}
