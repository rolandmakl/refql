# Keyset pagination (C6)

Use `keyset()` when the application knows the last record it displayed.
For example, the [player](QUERY.md) leaderboard sorts by descending score.
Players tied on score appear in ascending primary key order.

```cpp
constexpr auto score = refql::field<^^player::score>;
auto pages = refql::select<player>()
    .order_by(score.descending())
    .keyset()
    .limit(50);

auto first = refql::execute(db, pages);
if (first && !first->empty()) {
    auto next = refql::execute(db, pages.after(first->back()));
    // Handle the second page or its error here.
}
```

Reuse `pages` for each call to `after`. Pass the last record from the
previous page, even when the previous page was itself a continuation.
The query copies the ordered values and key into its operands. Releasing
the previous result is safe. An empty page ends the traversal.

## Runtime ordering

Resolve the persisted field name through the dynamic builder. Its `keyset()`
returns a `refql::result` so an invalid order or offset can fail before I/O.

```cpp
auto query = refql::dynamic_select<player>();
auto sort = query.resolve("score");
if (sort) {
    query.order_by(sort->descending()).limit(50);
    auto pages = query.keyset();
    if (pages) {
        auto first = refql::execute(db, *pages);
        if (first && !first->empty()) {
            auto next = refql::execute(db, pages->after(first->back()));
            // Handle the second page or its error here.
        }
    }
}
```

## Ordering and lifetime

- Use one ungrouped source with a primary key. Apply filters and ordering
  before `keyset()`. Set `limit` before or after it. Omitting the limit
  requests all remaining records.
- An empty order uses the ascending primary key. Both builders append
  missing [key components](COMPOSITE_KEYS.md) in declaration order,
  ascending. Explicit directions stay in effect. Repeated fields, terms
  after the complete key and any `offset` are rejected. Typed queries check these at compile time.
- The boundary is exclusive. A descending score of 80 followed by an
  ascending ID of 10 admits lower scores, NULL scores and other players
  scoring 80 with ID greater than 10. A NULL score at the boundary admits
  only subsequent NULL ties. Ascending orders place NULLs first.
- Sort fields must be copyable. The database must support ordering and
  equality on their stored representation. Use values that round-trip
  through the codec. A projection must retain enough data to supply the
  original record type with all ordered values, including the primary key.
- Streaming, projections and prepared SELECTs use the ordinary query
  interfaces. Prepare a continuation separately from the first page.
  A change in the NULL pattern can change the predicate shape, so the
  [prepared handle](PREPARED_SELECT.md) may reject that continuation.
- Each execution reads the database again. A row whose sort value changes
  can move across the boundary between calls. Choose a transaction and
  isolation level that preserve a snapshot if the application needs one.
  For a direct jump to a page number without a known boundary, use `offset`.

## Composite keyset comparisons

For the [indexed player](SCHEMA.md#composite-indexes), a typed query can
continue after `last_player` using the team and primary key together.

```cpp
auto pages = refql::select<player>()
    .order_by(refql::field<^^player::team>.ascending())
    .keyset().limit(50);
auto next = pages.after(last_player);
```

The dynamic builder uses the same boundary. Both backends can compare `(team, id)` to the last record's two values as
a single row. The ID is the automatic ascending tie breaker. Each value
is bound once, after any filter operands and before the limit. To page in
reverse order, order both the team and ID fields descending.
A descending team with the default ascending ID is a mixed order.

The row comparison applies to orders of at least two fields when
**all** order terms are non-nullable and have the same direction. A single
key uses a scalar comparison.

## Mixed orders and nullable fields

For the leaderboard above, declare
`[[=refql::composite_index{refql::desc("score"), refql::asc("id")}]]`
on the record and [create or verify the index](SCHEMA.md#composite-indexes).
Include the final key, even when refql appends it to the order automatically.
The index can have trailing fields. A full reversal of the matching prefix
also works. On PostgreSQL, use explicit directions for nullable fields so
the index places NULLs on the same side as the query.

A limited continuation after score 80 and ID 10 can seek three disjoint
ranges, in one statement. The example uses SQLite parameter notation.

```sql
score = ?1 AND id > ?2
score < ?1
score IS NULL
```

SQLite merges the ranges with `UNION ALL` and one final order and limit.
PostgreSQL also orders and limits each range. Once the cursor score is
NULL, only `score IS NULL AND id > ?1` remains. Each non-NULL cursor
value is bound once after the filters. Every branch shares those slots
and the final limit slot. Projected pages can omit the order fields.

Both builders use the declared index metadata without inspecting the
database during query construction. The first page is unchanged. Unlimited
continuations, orders above 32 terms, unmatched orders and queries exceeding
SQLite's compound SELECT limit use a single filter. Explicit user predicates
keep their existing semantics. The extra SQL can cost more on early pages.
See the [early and deep measurements](ORDERED_PAGES.md#directional-keyset-pages).

## Deep page benchmark

The [pagination workloads](../benchmarks/common/workloads.hpp) verify the
same 50 records at IDs 90,001 through 90,050 in a 100,000-row fixture.
Each iteration builds the query, executes it and materializes the records.
The keyset cases already know ID 90,000. The dynamic case also resolves
the sort field on each iteration. All three order by the indexed primary
key. Multi-column plans depend on the indexes and query planner.

The table reports median elapsed microseconds per page for seven randomly
interleaved repetitions with a 0.2 s minimum, using GCC 16.2 in Release mode.

| Backend | Offset | Typed keyset | Dynamic keyset |
|---|---:|---:|---:|
| SQLite 3.46.1 in memory | 2651.9 | 17.5 | 17.2 |
| SQLite 3.46.1 temporary file | 2816.2 | 20.6 | 20.2 |
| PostgreSQL 17.12 loopback | 5250.5 | 104.6 | 106.6 |

The gain here comes from avoiding a deep skip when the boundary is known.
These measurements exclude the cost of finding that boundary. The small
differences between typed and dynamic times vary across runs.
