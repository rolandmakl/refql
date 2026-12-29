# Runtime grouping and combined queries (M8b.3)

Resolve a persisted field in the input query, then pass the checked
selector to `group_by`. Use `project(refql::group_keys, ...)` to return
the selected keys together with typed aggregates. The C++ result type
stays fixed when the names, types or number of keys change.

## Example

Link `refql::sqlite_mapping`. This example counts readings per station.
Run with no argument to group by station name, or pass `id` to group by
the integer key. The left join keeps stations with no readings.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <string>

struct station
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

struct reading
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^station::id}]] int station_id;
};

int main(int argc, char** argv)
{
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<station>(*db) || !refql::create_table<reading>(*db)
        || !db->execute("INSERT INTO station VALUES (1,'North'),(2,'South')")
        || !db->execute("INSERT INTO reading VALUES (10,1),(11,1)"))
        return 1;

    constexpr auto stations = refql::source<station>;
    constexpr auto readings = refql::source<reading>;
    auto input = refql::select(stations)
        .left_join(readings, readings.column<^^reading::station_id>());
    auto key = input.resolve(stations, argc > 1 ? argv[1] : "name");
    if (!key)
        return 1;
    auto groups = input.group_by(*key);
    if (!groups)
        return 1;
    auto query = groups->order_by(key->ascending())
        .project(refql::group_keys, refql::count(readings.column<^^reading::id>()));

    auto rows = refql::execute(*db, query);
    if (!rows)
        return 1;
    for (const auto& [keys, count] : *rows) {
        if (key->name() == "name")
            std::cout << keys.get(stations.column<^^station::name>()).value();
        else
            std::cout << keys.get(stations.column<^^station::id>()).value();
        std::cout << " has " << count << " readings\n";
    }
}
```

With the default key the program prints

```text
North has 2 readings
South has 0 readings
```

The unmatched station contributes one joined row. Its reading ID is
NULL, so `count(reading_id)` returns zero. Using `count()` would return
one. To keep stations separate even if names repeat, group by both ID
and name. A WHERE predicate on the right source may remove unmatched
rows before grouping.

## Selecting keys

- Both `select` and `dynamic_select` accept runtime keys. Resolve fields
  after building the joins. Use `resolve(name)` for a unique persisted
  name or `resolve(source, name)` with a source token or source index.
  Unknown, transient and ambiguous fields return errors. Names never
  enter SQL as fragments.
- Pass one selector, several selectors, a braced list or an input range
  of selectors from the same scope. The runtime overload returns
  `result<grouped_query<...>>`. It copies the selected coordinates in order
  and rejects empty lists and duplicate keys. Resolve all keys when
  composing a runtime list. An all-typed list uses the
  [typed overload](GROUPING.md) and its compile-time checks.
- The grouped builder owns the input query. Calls on named builders copy
  them and calls on temporaries move them. No query construction performs
  I/O. A description borrows its builder's storage.

## Result contract

| Projection | Each result row |
|---|---|
| `project(refql::group_keys)` | An owning `dynamic_row` with one value per key |
| `project(refql::group_keys, refql::count(), refql::avg(value))` | A tuple of the key row, `std::int64_t` and `std::optional<double>` |
| `project(refql::count())` | A signed 64-bit count per group |
| `project(typed_field, refql::count())` | A typed tuple, with key membership checked at execution |

The marker expands all keys in grouping order and comes first. Only typed
aggregates may follow it. Their result types follow the
[aggregate rules](AGGREGATES.md). A fully typed projection also supports
explicit named assignments. Every grouped query requires a projection.

The [dynamic row](DYNAMIC_PROJECTIONS.md) owns its values. Access a field
by its typed expression, by its checked selector or through the ordered
`values()` span. The variant index identifies the persisted field in the
source scope, even for equal C++ types and repeated roles. An unselected
field returns an error. A selected NULL gives an empty optional. A
[LEFT JOIN](JOINED_QUERIES.md) makes even required fields from the right
source optional. SQLite groups NULLs together per key.

## Filtering and ordering

Use typed aggregates in `having` and `order_by`. A runtime key also supports
the checked [dynamic predicate operations](DYNAMIC.md) and ascending or
descending order. For example, after checking the result of
`auto filter = key->in({1, 2})`, use
`groups->having(*filter).having(refql::count() > 1)` to combine the
two conditions with AND. Dynamic key predicates can form Boolean trees
with other dynamic predicates. Aggregate comparisons stay typed.

Source and operand types are checked where known at compile time. Before
either execution mode dispatches, every bare field in projection, ordering
and HAVING must match a selected key, including inherited ordering and
nested predicates. Aggregate arguments may reference other in-scope
fields. A non-key returns a query error. Projection operands bind first,
followed by WHERE, computed keys, HAVING, ordering, limit and offset. Each list consumes one
slot per value. An empty list evaluates to false and consumes no slots.

A [stream](STREAMING.md) owns a copy of the decoder and can outlive
the query. For a computed key chosen by persisted name use
[`resolve_as<T>` and typed grouping](GROUPING.md#computed-keys-and-having).
See the [backend description](BACKENDS.md#grouping-and-having),
[SQL comparisons](../tests/query/dynamic_grouping.cpp)
and [compile-time rejections](../tests/query/invalid.cpp).
