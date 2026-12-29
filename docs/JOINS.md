# Foreign-key joins (M8a.2)

Use a join for flat rows, such as one row per book and author pair.
For one result per parent with optional records or nested collections,
see [choosing a loading strategy](RELATIONSHIP_LOADING.md#choosing-a-loading-strategy).

`inner_join` and `left_join` add one [source](SOURCES.md) at a time.
Pass the new source first and the referencing column second. The column's
[foreign-key annotation](SCHEMA.md#foreign-keys) or
[logical reference](RELATIONS.md#sql-views) supplies the target.
Source order determines which rows a left join preserves. For a join
without a declared relationship, use an [explicit field comparison](RELATIONAL_QUERIES.md#cardinality-and-composition)
or two resolved column names. A [composite relationship](COMPOSITE_KEYS.md#joins)
or several explicit comparisons joined with `&&` add multiple conditions to
one ON clause. Runtime names use a range of `refql::join_condition` values.

## Example

Link `refql::sqlite_mapping`. This self-join returns every employee and the
name of their manager when present.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>
#include <refql/tag.hpp>

#include <iostream>
#include <optional>
#include <string>
#include <tuple>

struct employee
{
    [[=refql::primary_key{}]] int id;
    std::string name;
    [[=refql::foreign_key{^^employee::id}]] std::optional<int> manager_id;
};

int main()
{
    constexpr auto staff = refql::source<employee, refql::tag<>>;
    constexpr auto manager = refql::source<employee, refql::tag<>>;
    auto query = refql::select(staff)
        .left_join(manager, staff.column<^^employee::manager_id>())
        .order_by(staff.column<^^employee::id>().ascending())
        .project(staff.column<^^employee::name>(), manager.column<^^employee::name>());

    static_assert(std::same_as<decltype(query)::row_type,
                               std::tuple<std::string, std::optional<std::string>>>);

    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<employee>(*db))
        return 1;
    if (!db->execute("INSERT INTO employee VALUES (1,'Ada',NULL),(2,'Bo',1)"))
        return 1;
    auto rows = refql::execute(*db, query);
    if (!rows)
        return 1;
    for (const auto& [name, boss] : *rows)
        std::cout << name << " -> " << boss.value_or("(none)") << '\n';
}
```

The program prints the following rows.

```text
Ada -> (none)
Bo -> Ada
```

Changing `left_join` to `inner_join` keeps only Bo's row. Both names
then have type `std::string`. The foreign key itself remains optional.

## Choosing the relationship

Each comparison connects the new source to an existing source.
The same referencing column works in both directions. In the example,
`staff.manager_id` references `manager.id`.

| Traversal | Expression |
|---|---|
| Employee to manager | `select(staff).left_join(manager, staff.column<^^employee::manager_id>())` |
| Manager to direct reports | `select(manager).left_join(staff, staff.column<^^employee::manager_id>())` |
| Direct reports of a particular role when several parents are in scope | `base.left_join(report, report.column<^^employee::manager_id>(), manager)` |

A reverse join returns one row per matching child. A left join also
returns one row for a parent without children. Use the third argument
on a reverse join to identify an existing parent when several roles match.
Chaining calls extends the scope in order. Each call must introduce a
distinct source. Multiple foreign keys to the same table can each use
their own target role.

Sorting a column from a left-joined source places NULLs first in ascending
order and last in descending order. This applies even to a required column
when the join finds no match. A [multi-condition join](COMPOSITE_KEYS.md#joins)
still introduces just one source.

For a child type that occurs exactly once across the existing and new
sources, `refql::field<^^child::parent_id>` or
`refql::relationship<^^child::parent_id>{}` also identifies the link.
Self-joins require a qualified foreign key. A missing annotation, unrelated
endpoint, ambiguous role or duplicate source fails at compile time.

## Filters and results

- Combine typed filters across sources with `&&`, `||` and `!`. Each leaf
  must resolve in the query scope. Use qualified columns for repeated
  entities. Ordering, paging and parameter order follow the
  [typed query contract](QUERY.md).
- A left join makes every column of the newly introduced source nullable.
  Use a qualified column for a NULL test on a normally required member,
  such as `manager.column<^^employee::id>().is_null()`. This selects staff
  without a matching manager. A comparison such as `manager_id > 0` in
  WHERE excludes unmatched rows because the comparison yields UNKNOWN.
- End the query with `project`. One field gives a scalar and several give
  a tuple in selection order. A nullable source yields `std::optional<T>`
  even for a required member. An existing optional stays a single optional.
  Select a required key alongside a nullable value when the caller must
  distinguish a missing row from a stored NULL.
- Selecting the same member from different roles is valid. Selecting the
  same source and field twice is an error. Both [eager](PROJECTIONS.md)
  and [streaming](STREAMING.md) reads decode by position using checked
  codecs. Invalid values still produce errors.

M8a.3 extends this API with [named outputs and runtime composition](JOINED_QUERIES.md).
Complete the join list before calling `.dynamic()`. The resulting builder
accepts conditional filters, variable-length `in` lists and runtime fields.
Both builders support `project<R>(into<^^R::member>(column), ...)` and
runtime-selected columns.

See the [SQLite comparisons](../tests/query/joins.cpp),
[negative compilation cases](../tests/query/invalid.cpp) and
[backend request contract](BACKENDS.md#request-contract).
