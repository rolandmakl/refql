# Typed grouping and HAVING (M8b.2)

Use `where` to filter input rows, `group_by` to name the keys and
`having` to filter the resulting groups. Finish with an explicit
`project`. A group can contain several records, so the builder has no
implicit entity result.

## Example

Link `refql::sqlite_mapping`. This example returns the busiest stations
with at least two readings in the selected batch. An unmeasured reading
counts toward the threshold and contributes nothing to the mean.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <optional>

struct reading
{
    int batch;
    int station;
    std::optional<int> value;
};

int main()
{
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<reading>(*db)
        || !db->execute("INSERT INTO reading VALUES (1,7,3),(1,7,NULL),(1,7,6),"
                        "(1,2,NULL),(1,2,NULL),(1,3,9),(2,3,8)"))
        return 1;

    constexpr auto station = refql::field<^^reading::station>;
    constexpr auto value = refql::field<^^reading::value>;
    int batch = 1;
    int minimum = 2;
    auto query = refql::select<reading>()
        .where(refql::field<^^reading::batch> == batch)
        .group_by(station)
        .having(refql::count() >= minimum)
        .order_by(refql::count().descending(), station.ascending())
        .project(station, refql::count(), refql::avg(value));

    auto rows = refql::execute(*db, query);
    if (!rows)
        return 1;
    for (const auto& [id, count, mean] : *rows) {
        std::cout << id << " had " << count << " readings";
        if (mean)
            std::cout << " with mean " << *mean;
        std::cout << '\n';
    }
}
```

The example prints

```text
7 had 3 readings with mean 4.5
2 had 2 readings
```

## Group and result types

- Pass one or more distinct persisted fields to `group_by`. Use qualified
  fields to distinguish source roles. The compiler resolves each key to a
  source and field index. Two ways of naming the same field identify one key.
- Every bare field in `project`, `having` or `order_by` must be a key.
  An [aggregate](AGGREGATES.md) may use any compatible in-scope field.
  You may filter or sort by an aggregate without returning it.
- Select any nonempty combination of keys and aggregates. One expression
  yields a scalar and several yield a tuple. For a named result, assign
  every persisted output member explicitly with `refql::into<^^R::member>`
  and pass the assignments to `project<R>`. Member types must match
  exactly, including optionality. Both `execute` and `stream` use the
  same decoder.
- SQLite groups NULLs together for each key. A nullable key stays optional.
  Each group has its own counts and optional aggregates. Empty input yields
  zero groups. An [ungrouped summary](AGGREGATES.md) yields one row on
  empty input before paging.

## Conditions, ordering and lifetime

Combine typed comparisons with `&&`, `||` and `!`. Repeated `having` calls
combine with AND. Comparisons use the aggregate's unwrapped result type,
so `avg(value) > 3.0` binds a double and `count() >= 2` binds a signed
64-bit integer. Use `is_null()`, `is_not_null()` or comparisons with
`std::nullopt` on nullable keys or optional aggregates. Counts are always
present. A predicate that evaluates to SQL NULL excludes the group.

Both typed and [dynamic builders](DYNAMIC.md) can supply the input rows.
Apply runtime filters and variable-length `in` lists before grouping.
For selectors chosen at runtime, see [runtime grouping](DYNAMIC_GROUPING.md).
An existing order must use grouping keys.
The compiler checks static ordering and execution checks dynamic ordering
before backend dispatch. Additional `order_by` calls append terms.
Limit and offset always apply to the final groups.

Grouping a named builder copies it. Grouping a temporary moves it.
The grouped builder owns its input, HAVING values, predicate nodes and
ordering. Chaining returns a new value. The description borrows storage
from the builder, so keep it alive and unmoved while inspecting a
description. Building the query performs no I/O. Both execution modes
bind WHERE operands first, then HAVING operands, limit and offset.
A stream owns its cursor after opening and can outlive the query.

See the [SQLite comparisons](../tests/query/grouping.cpp),
[compile-time rejections](../tests/query/invalid.cpp) and
[backend contract](BACKENDS.md#grouping-and-having).
