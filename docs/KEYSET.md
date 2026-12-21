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
- An empty order uses the ascending primary key. Other orders gain that
  key as the final tie breaker unless it is already last. Specify the key
  last to choose its direction. Repeated fields, a non-final primary key
  and any `offset` are rejected. Typed queries check these at compile time.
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
key uses a scalar comparison. Mixed orders and nullable columns retain
the expanded predicate, including explicit NULL tests. The query works
without an index. An ordered index covering the same fields can let the
engine seek directly to the boundary. See the [measurements](ORDERED_PAGES.md).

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
