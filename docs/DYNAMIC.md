# Dynamic SELECT queries (M6b)

For [joined queries](JOINED_QUERIES.md), call `.dynamic()` after the last
join and use `query.resolve(source, name)` to select a field by role.

Link `refql::sqlite_mapping` and use the same headers as for
[typed queries](QUERY.md). This example builds a query before opening
the connection. The caller supplies an optional filter, a list of names
and a persisted column name for sorting.

```cpp
#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct player
{
    std::string name;
    std::optional<int> score;
};

refql::result<refql::dynamic_select_query<player>>
search(std::optional<int> minimum, const std::vector<std::string>& names,
       std::string_view sort_by)
{
    auto sort = refql::dynamic_field<player>::resolve(sort_by);
    if (!sort)
        return refql::unexpected(sort.error());

    auto q = refql::dynamic_select<player>();
    if (minimum)
        q.where(refql::field<^^player::score> >= *minimum);
    q.where(refql::field<^^player::name>.in(names));
    q.order_by(sort->descending()).limit(1);
    return q;
}

int main()
{
    auto query = search(50, {"Ada", "Dan"}, "score");
    if (!query)
        return 1;
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<player>(*db))
        return 1;
    if (!db->execute("INSERT INTO player VALUES ('Ada',75), ('Dan',40), ('Eve',90)"))
        return 1;
    auto rows = refql::execute(*db, *query);
    if (!rows)
        return 1;
    for (const auto& row : *rows)
        std::cout << row.name << '\n';
}
```

The example prints `Ada`. The bound values are 50, "Ada", "Dan" and 1.
The temporary list has already been destroyed when execution begins.

## Choosing the builder

- `dynamic_select<T>()` returns a `dynamic_select_query<T>`. Calls on a
  named builder mutate it and return a reference. Chaining on a temporary
  returns an owning value. Copy a builder to branch a search independently.
  Copies require copyable operand types.
- `auto q = base.dynamic();` preserves an existing typed query's predicate,
  ordering, limit and offset. An lvalue is copied and an rvalue is moved.
  Passing a dynamic predicate such as `field<^^player::score>.in(scores)`
  to a static query's `where` also returns a dynamic builder.
- Repeated `where` calls combine with AND. Omitting them selects all rows.
  Use `&&`, `||`, `!` and parentheses to combine static and dynamic
  predicates from the same record type. Sorting appends terms in priority
  order. The last limit and offset win independently. Both builders use
  the [same paging and NULL rules](QUERY.md).
- Construction performs no database I/O. Calling `execute(db, q)` gives
  `result<std::vector<T>>` containing complete records by default. Finish
  with a [typed projection](PROJECTIONS.md) or a [runtime-selected
  projection](DYNAMIC_PROJECTIONS.md) to choose a different row type.
  [Streaming](STREAMING.md) uses the same queries and preserves their row
  types. Filters and sorting preserve the projection. Synchronize mutations with any concurrent
  use. A description borrows spans until mutation, move or destruction.

## Selecting a field at runtime

Use `dynamic_field<T>::resolve(name)` to look up an exact, case-sensitive
persisted name, including any `column` override. The result holds a validated
field index. It borrows no input text. Unknown, transient, ambiguous and
qualified names fail unless the input exactly matches one persisted name.
The backend quotes the canonical identifier. Operators and directions come
from the API. No SQL fragments are accepted.

A resolved field exposes `index()`, `name()`, `nullable()`, `ascending()` and
`descending()`. Its `equal`, `not_equal`, `less`, `less_equal`, `greater`,
`greater_equal`, `is_null`, `is_not_null` and `in` methods return
`result<dynamic_predicate<T>>`. The following filter can be used in a function returning
a compatible `refql::result`.

```c++
auto selected = refql::dynamic_field<player>::resolve(filter_by);
if (!selected)
    return refql::unexpected(selected.error());
auto predicate = selected->greater_equal(minimum);
if (!predicate)
    return refql::unexpected(predicate.error());
q.where(std::move(*predicate) || refql::field<^^player::score>.is_null());
```

Here `minimum` is an `int`. Selecting `score` succeeds and selecting `name`
fails before the query is changed. NULL tests require an optional field.
A known field such as `field<^^player::name>` retains compile-time operand
checks even inside a dynamic builder. Both paths use the same compatibility
rules. Parse external values into the intended C++ types before comparing.

## Membership and binding

`in` consumes an input range once and owns its elements. Passing an
ordinary lvalue vector copies its elements. Passing a disposable non-const
`std::vector` or `std::array` as an rvalue allows the builder to move
from its elements, including move-only values. Temporary spans borrow
their input and leave it intact. For other ranges, the expression
`values | std::views::as_rvalue` explicitly permits moving from the
underlying elements, including through a view. For text, use a range
of strings or string views, or a braced list of string literals.
Braced string literals preserve embedded NULs just like typed comparisons.
Use explicit lengths when creating views from pointers. An optional column
takes a range of its underlying type. Optional elements are rejected.
To include NULL rows, use `score.in(values) || score.is_null()` with a
typed field. A nonempty list follows SQL three-valued logic. An empty
list is false even for a NULL column, so its negation is always true.
Omit the predicate explicitly if an empty application filter means all rows.

The builder stores [linked nodes](AST.md#generated-statements) in postorder
and a vector of variants generated from
the reflected fields. The alternative index identifies the persisted
column even when two columns have the same C++ type. Each operand takes
space for the largest alternative plus variant bookkeeping. A view used
for a string field becomes an owned string. User-defined types remain
responsible for owning their resources.

Parameter slots follow predicate order from left to right, with one slot
per list element in iteration order. NULL tests and empty lists consume
none. Limit and offset follow in that order. SQLite checks the total against
the connection's parameter limit before preparing and returns `SQLITE_TOOBIG`
on overflow. The caller decides how to handle oversized inputs.

See the [SQLite comparison tests](../tests/query/dynamic.cpp), [negative
compilation cases](../tests/query/invalid.cpp) and [ADL dispatch test](../tests/query/dispatch.cpp).
