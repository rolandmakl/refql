# Relationships and qualified sources (M8a.1)

A source identifies one occurrence of an entity in a query. Give it a role
type when two occurrences need distinct identities. A relationship describes
a foreign key or a [logical reference](RELATIONS.md#sql-views). Neither operation performs I/O or follows the
relationship. Use an [explicit join](JOINS.md) to read related rows.

## Example

Link `refql::sqlite_mapping`. This example checks the relationship at
compile time and uses a qualified employee query to read the matching names.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <optional>
#include <string>

struct department
{
    [[=refql::primary_key{}]] int id;
};

struct employee
{
    int id;
    std::string name;
    [[=refql::foreign_key{^^department::id}]] std::optional<int> department_id;
};

using works_in = refql::relationship<^^employee::department_id>;
static_assert(std::same_as<works_in::target_type, department>);
static_assert(works_in::target_member == ^^department::id);

struct staff_role {};
constexpr auto staff = refql::source<employee, staff_role>;

auto names_in(int number)
{
    auto department_id = staff.column<^^employee::department_id>();
    auto name = staff.column<^^employee::name>();
    return refql::select(staff)
        .where(department_id == number)
        .order_by(name.ascending())
        .project(name);
}

int main()
{
    auto query = names_in(5);
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<department>(*db) || !refql::create_table<employee>(*db))
        return 1;
    if (!db->execute("INSERT INTO department VALUES (5)")
        || !db->execute("INSERT INTO employee VALUES (1,'Ada',5),(2,'Dan',NULL)"))
        return 1;
    auto rows = refql::stream(*db, query);
    if (!rows)
        return 1;
    for (const auto& name : *rows) {
        if (!name)
            return 1;
        std::cout << *name << '\n';
    }
}
```

This prints `Ada`. The selection reads only the employee table. SQLite
binds the department number as an ordinary value. Use `execute(*db, query)`
to collect the same rows eagerly.

## Relationship descriptors

Include `<refql/reflection/relationship.hpp>` for standalone access.
`relationship<^^T::member>` requires a persisted member with a
[foreign key](SCHEMA.md#foreign-keys) or a logical `references` annotation. It exposes the following information.

| Property | Meaning |
|---|---|
| `source_type`, `target_type` | C++ record types at each endpoint |
| `source_member`, `target_member` | Reflected data members |
| `source_column_index`, `target_column_index` | Zero-based indexes within each persisted descriptor |
| `metadata` | Resolved target table and column names and referential actions |

The descriptor reads the original annotation and reuses the schema checks.
References to unique columns and self-references work. Transient members
occupy no persisted index. A schema declaration alone never fetches a
related row.

## Sources and scopes

For a local role, include `<refql/tag.hpp>` and use
`constexpr auto staff = refql::source<employee, refql::tag<>>;`.
Each fresh `tag<>` uses a captureless lambda as a default template argument.
On the pinned GCC 16.2 compiler, separate occurrences produce distinct
types at compile time. No lambda runs. Reuse the token or declare
`using staff_role = refql::tag<>;` once to retain its identity. A named
role such as `struct staff_role {};` is also useful for shared interfaces.

- `source<T, Role>` is a constexpr token. The C++ role type identifies the
  source. SQLite chooses its own alias and quotes the mapped identifiers.
  No role spelling or user-provided SQL text is sent to the backend.
- `select(source<T>)` and `select<T>()` use the same default source.
  `dynamic_select(token)` and `select(token).dynamic()` preserve the role.
  Both builders expose `query.column<^^T::member>()` as a convenience.
- A qualified column keeps its role through comparisons, Boolean composition,
  `in`, ordering and projection. A field from a role outside the query
  scope fails compilation, even when the entity type matches.
  Unqualified `field<^^T::member>` remains valid for a unique occurrence.
  A runtime `dynamic_field<T>` resolves against the single source of `T`.
  For [joined selections](JOINED_QUERIES.md), `query.resolve(token, name)`
  produces a selector that carries the full source scope.
- C++26 reflection identifies each persisted member and its parent type.
  The compiler resolves each typed reference to a `column_ref` containing
  a source index and a persisted field index. Predicates, ordering and
  output columns use the same coordinates. These indexes are separate from
  one-based parameter slots and zero-based output positions.

For the example above, the following properties are known at compile time.

```c++
using scope = decltype(refql::select(staff))::scope_type;
static_assert(scope::contains<decltype(staff)>());
static_assert(scope::index_of<decltype(staff)>() == 0);
static_assert(!scope::nullable<decltype(staff)>());
static_assert(scope::resolve<^^employee::name>() == refql::column_ref{0, 1});
```

A `query_scope<source_info<T, Role, Nullable>, ...>` can describe several
distinct roles for compile-time checks. The nullable flag describes a
source occurrence, independently of optional fields in the record. An
unqualified member must resolve to exactly one occurrence of its entity.
Each [foreign-key join](JOINS.md) extends the scope with one source.

See the [SQLite and scope tests](../tests/query/sources.cpp), [negative
compilation cases](../tests/query/invalid.cpp) and [backend contract](BACKENDS.md).
