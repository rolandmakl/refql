# Typed SELECT queries (M6a)

Link `refql::sqlite_mapping`. Include `<refql/query.hpp>` for the builder
and `<refql/sqlite.hpp>` for the SQLite backend. The example uses CRUD for
setup. A query can also read a keyless mapped record from an existing table.

```cpp
#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

struct player
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::string name;
    std::optional<int> score;
};

auto leaderboard(int minimum, std::string_view excluded)
{
    using refql::field;
    constexpr auto score = field<^^player::score>;
    constexpr auto name = field<^^player::name>;

    return refql::select<player>()
        .where(score >= minimum && name != excluded)
        .order_by(score.descending(), name.ascending())
        .limit(10);
}

int main()
{
    auto query = leaderboard(50, std::string{"Guest"});
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<player>(*db))
        return 1;
    if (!refql::insert(*db, player{0, "Ada", 75})
        || !refql::insert(*db, player{0, "Guest", 90}))
        return 1;

    auto rows = refql::execute(*db, query);
    if (!rows) {
        std::cerr << rows.error().message << '\n';
        return 1;
    }
    for (const auto& row : *rows)
        std::cout << row.name << '\n';
}
```

The program prints `Ada`. The temporary string passed into `leaderboard`
has already been destroyed by the time the connection opens.

## Building a query

An [ungrouped aggregate projection](AGGREGATES.md) summarizes the
filtered input. It requires an explicit selection of aggregate expressions.
Ordering by a source field is invalid for that summary. Paging applies to
the output row. To produce one result per distinct set of keys, use
[typed grouping and HAVING](GROUPING.md).

Use [typed sources](SOURCES.md) to qualify fields by role. The default
`select<T>()` is equivalent to `select(source<T>)`.

- `refql::field<^^T::member>` resolves a persisted field of `T`. The compiler
  rejects transient and static members. For [joined queries](JOINS.md)
  the compiler checks every predicate leaf and sort term against the
  source scope. Qualify fields when an entity occurs more than once.
- Put the field on the left of `==`, `!=`, `<`, `<=`, `>` or `>=`. Use the
  member's value type, unwrapping one `std::optional`. Numeric conversions
  must be non-narrowing under list initialization. Use a matching type for
  unsigned values. Boolean fields take booleans. Custom values use their
  backend codec, so comparisons follow the stored representation.
- Operands are captured by value. For a `std::string` column, string views
  and literals become owned strings. Character arrays preserve embedded
  NULs and drop one final terminator. For a pointer, supply a valid
  `std::string_view` with the intended length. A custom type must own its
  resources for the lifetime of the query.
- Compose predicates with `&&`, `||`, `!` and parentheses. C++ precedence
  determines the tree. Overloaded Boolean operators construct both operands.
  Repeated `where` calls combine with AND. Omitting `where` selects all rows.
- Test optional fields with `is_null()`, `is_not_null()`, `== std::nullopt`
  or `!= std::nullopt`. These consume no parameter. Ordinary comparisons
  against a NULL column yield SQL UNKNOWN, which stays UNKNOWN under NOT.
  WHERE keeps only TRUE. Unwrap runtime optionals explicitly before comparing.
- `order_by` accepts one or more `ascending()` or `descending()` terms.
  Additional calls append lower-priority terms. SQLite determines collation
  and NULL ordering. Include a unique tie breaker for repeatable paging.
- [Keyset pagination](KEYSET.md) uses `keyset().after(last)` to continue
  after a known record. It adds the primary key to break ties if needed.
- `limit` and `offset` each take an integer in [0, INT64_MAX]. The last
  call of each kind wins. Zero limit returns no rows. Offset alone skips
  rows without imposing a maximum. Invalid counts fail at execution before
  backend dispatch.

Builder calls return values. An explicit object parameter (`this auto self`)
copies an lvalue query and moves an rvalue, so a saved query can serve as
the starting point for several variants. Extending the query generally
changes its type. Use [dynamic queries](DYNAMIC.md) for conditional clauses,
runtime field choices and variable-length `in` lists. For [joined queries](JOINED_QUERIES.md),
add all sources before converting. Calling `.dynamic()`
preserves the current query. Passing a dynamic predicate to `where` also
returns a dynamic builder.

Both builders support [typed projections](PROJECTIONS.md). Use `.project`
last to select a scalar, a tuple or a named record. Both builders also
accept [runtime-selected columns](DYNAMIC_PROJECTIONS.md). The result below
describes the default full-entity query.

## Execution and backend contract

For incremental reads, [`refql::stream(db, query)`](STREAMING.md) accepts
the same builders and projections and exposes a single-pass result set.

`refql::execute(db, query)` returns `refql::result<std::vector<T>>`. Each
execution prepares and runs one statement on the supplied SQLite connection.
It uses the active transaction and returns complete owning records in memory.
An empty result is a successful empty vector. Errors from preparing, binding,
stepping or decoding propagate without a partial result. Construction,
copying and moving perform no database I/O.

For the example above, the compiler resolves the column indexes in the
persisted descriptor and stores the following [tree](AST.md#generated-statements)
in postorder using `std::define_static_array`. The last node is the root.
It points back two positions to the first comparison. That comparison
links forward one position to its sibling.

| Node | Source index | Field index | Parameter |
|---|---|---|---|
| greater_equal | 0 | 2 (score) | 1 |
| not_equal | 0 | 1 (name) | 2 |
| logical_and | — | — | — |

The query object owns the values. Its type supplies a [description](../include/refql/query/description.hpp)
with spans of nodes and sort terms plus flags for limit and offset. A
[select request](../include/refql/operations.hpp) borrows callbacks to bind
values and decode rows synchronously. Predicate slots start at one and
follow left-to-right traversal, then limit and offset in that order, even
if the caller wrote `offset` first.

[ADL](BACKENDS.md) selects the compiled `execute_select` overload. SQLite
[traverses the tree](../src/sql/select.hpp) at runtime,
quotes column names, groups each operation and binds through the existing
codecs. Calling `leaderboard` again with different values yields the same
SQL shape. One-shot execution prepares a fresh statement each time.
For repeated queries use [prepared SELECTs](PREPARED_SELECT.md) to
retain one operation and pass a fresh query to each execution.

See the [SQLite comparison and lifetime tests](../tests/query/execution.cpp),
[compile-time checks](../tests/query/expressions.cpp) and
[non-SQL range backend](../tests/query/range.cpp).
