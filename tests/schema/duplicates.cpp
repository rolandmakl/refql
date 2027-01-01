#include <refql/sqlite/schema.hpp>

struct duplicate_objects { int id; };
consteval auto schema_of(std::type_identity<duplicate_objects>)
{
    auto id = refql::field<^^duplicate_objects::id>;
    return refql::schema{refql::index{"duplicate", id}, refql::check{"duplicate", id > 0}};
}

struct duplicate_terms { int id; };
consteval auto schema_of(std::type_identity<duplicate_terms>)
{
    auto id = refql::field<^^duplicate_terms::id>;
    return refql::schema{refql::index{"twice", id, id.descending()}};
}

void duplicates()
{
    (void)refql::sqlite::schema_sql<duplicate_objects>();
    (void)refql::sqlite::schema_sql<duplicate_terms>();
}
