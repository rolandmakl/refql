#include <refql/sqlite/schema.hpp>

struct chained_formula {
    int price;
    [[=refql::generated_column{refql::field<^^chained_formula::price> * 2}]] int subtotal;
    [[=refql::generated_column{refql::field<^^chained_formula::subtotal> * 3}]] int total;
};

auto statements = refql::sqlite::schema_sql<chained_formula>();
