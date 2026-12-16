# Typed projections (M7a)

For [aggregate projections](AGGREGATES.md), pass aggregate expressions
to the same `project` operation. One ungrouped summary can be a scalar,
a tuple or a record mapped with `into`.

Call `project` after building a [typed](QUERY.md) or [dynamic](DYNAMIC.md)
query to choose which fields to retrieve. See [runtime-selected projections](DYNAMIC_PROJECTIONS.md)
when the column list depends on input. Both builders use the same
`refql::execute(db, query)` function. Link `refql::sqlite_mapping` for SQLite.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

struct player
{
    int id;
    std::string name;
    std::optional<int> score;
};

struct summary
{
    std::optional<int> score;
    [[=refql::column{"name"}]] std::string label;
};

int main()
{
    using refql::field;
    constexpr auto name = field<^^player::name>;
    constexpr auto score = field<^^player::score>;

    auto base = refql::dynamic_select<player>();
    base.where(field<^^player::id> > 0).order_by(score.descending()).limit(1);

    auto names = base.project(name);
    auto pairs = base.project(name, score);
    auto summaries = base.project<summary>();

    static_assert(std::same_as<decltype(names)::row_type, std::string>);
    static_assert(std::same_as<decltype(pairs)::row_type,
                               std::tuple<std::string, std::optional<int>>>);
    static_assert(std::same_as<decltype(summaries)::row_type, summary>);

    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<player>(*db))
        return 1;
    if (!db->execute("INSERT INTO player VALUES (1,'Ada',75), (2,'Dan',NULL)"))
        return 1;

    auto rows = refql::execute(*db, summaries);
    if (!rows || rows->empty())
        return 1;
    std::cout << rows->front().label << '\n';
}
```

This prints `Ada`. Only the last query runs. Its SELECT list has `score`
and `name` in that order. SQLite uses `id` to filter without returning it.
The record mapper matches the `label` member to the persisted name `name`.

## Choosing a result type

These rules apply to a single source. [Joined queries](JOINS.md) require
an explicit projection and preserve outer-join nullability. They also
support [explicit output assignments and runtime fields](JOINED_QUERIES.md).

| Final construction step | Row type | Mapping |
|---|---|---|
| Omit `project` | Source entity `T` | All persisted fields |
| `project(field)` | Declared member type | One checked value |
| `project(first, second, ...)` | `std::tuple<...>` | Checked values in argument order |
| `project<R>()` | Reflected record `R` | Complete record matched by persisted names |

A projected query exposes `entity_type` and `row_type`. The return type of
`execute` is `refql::result<std::vector<row_type>>`. A named record with just
one persisted member still produces that record. For multiple explicit
fields, a structured binding such as `const auto& [label, points] = row`
uses the order passed to `project`.

The compiler checks field ownership and rejects empty, duplicate, ambiguous
or transient selections. Named output members match a unique persisted
source name exactly, including any `column` overrides. Types must match
including `std::optional` in either direction. Output members marked
`transient` keep their default initialization under the existing
[record mapping rules](MAPPING.md). The source must still be a mapped
entity. Named output records need a compatible backend record mapper.

## Ownership and execution

A projected query owns its base query. Calling `project` on an lvalue copies
the query and calling it on an rvalue moves it. Build filters, ordering and
paging first. You can reuse the same base with different projections.
The result type is fixed at compile time even when filters and sort fields
are chosen at runtime.

The backend receives [ordered field indexes](BACKENDS.md) alongside the
source table metadata. A generated list has a known order, so scalar and
tuple decoding use zero-based output positions. Named records use the
existing name-based decoder. All forms use checked codecs. A NULL becomes
an empty optional only for a nullable field. A failed read or conversion
during `execute` returns an error and discards previously decoded rows.
[`stream`](STREAMING.md) delivers one row at a time and reports the error
at the failing step.

Decoded values own their data and survive statement and connection destruction. Selecting a subset does not validate the live
schema. Use `validate_table<T>` separately when the full schema matters.

See the [SQLite tests](../tests/query/projection.cpp), [negative compilation
cases](../tests/query/invalid.cpp) and [independent backend](../tests/query/dispatch.cpp).
