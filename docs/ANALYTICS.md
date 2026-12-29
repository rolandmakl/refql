# CTEs and window functions

Include `<refql/query.hpp>` and your backend header. A common table
expression (CTE) names a query result for one statement. A window
function calculates a value for each row using related rows.
The [shared examples and tests](../tests/shared/analytics.hpp) run on
SQLite and PostgreSQL.

## Top three sales per shop

Rank the rows inside each shop. Use the result as a source to filter
on the computed position. The second ordering field breaks ties.

```cpp
struct sale
{
    [[=refql::primary_key{}]] int id;
    int shop;
    std::optional<int> amount;
    std::string label;
};

struct ranked
{
    int id;
    std::int64_t position;
};

constexpr auto id = refql::field<^^sale::id>;
constexpr auto shop = refql::field<^^sale::shop>;
constexpr auto amount = refql::field<^^sale::amount>;
constexpr auto scores = refql::cte<ranked, refql::tag<>>;

auto order = refql::window()
    .partition_by(shop)
    .order_by(amount.descending(), id.ascending());

auto ranking = refql::select<sale>().where(amount.is_not_null())
    .project<ranked>(
        refql::into<^^ranked::id>(id),
        refql::into<^^ranked::position>(refql::row_number().over(order)));

constexpr auto position = scores.column<^^ranked::position>();
constexpr auto key = scores.column<^^ranked::id>();
auto best = refql::with(scores.as(ranking),
    refql::select(scores).where(position <= 3).order_by(key.ascending()));

auto rows = refql::execute(db, best);
```

The result is an owning `std::vector<ranked>` inside `refql::result`.
The window's order controls the calculation. The outer `order_by`
determines the order of returned rows. Filtering the input changes the
rows participating in the calculation. Filtering the CTE's output acts
on the already calculated values.

## Sources and dependencies

- `cte<T>` is a read-only token. It creates no database object and performs
  no I/O. Use `cte<T, Role>` for independent definitions with the same
  record type. `token.alias<OtherRole>()` gives another occurrence of the
  same definition for a self join.
- `token.as(query)` accepts a full record or a named projection with the
  declared record type. `into` assignments can reorder members. CTE column
  names follow projection order and honor column annotations.
- For runtime field projections, `as` returns a checked result. Fields
  map positionally to the output record in persisted declaration order.
  Width, underlying types and optionality must match.
- `with(a.as(input), b.as(derived), body)` owns all three queries. Each
  definition can read earlier definitions. Source identity, declaration
  order and duplicate definitions are checked at compile time. Executing
  a stand-alone read from an unbound token fails before running SQL.
- Use CTE tokens wherever a read source is expected, including joins.
  Complete the inner and outer queries before calling `with`. Combine
  queries using the [M13 operations](RELATIONAL_QUERIES.md) or pass a
  completed read to `insert_select`. Physical schema, indexes and
  uniqueness are independent of the CTE's output record.

## Recursive queries

Supply a seed and one step with matching output records and layout.
The step references the CTE exactly once. This example assumes a sale
with ID 1 and generates the numbers 1 through 5.

```cpp
struct number { int n; };
constexpr auto sequence = refql::cte<number>;
constexpr auto n = sequence.column<^^number::n>();

auto seed = refql::select<sale>().where(id == 1)
    .project<number>(refql::into<^^number::n>(id));
auto step = refql::dynamic_select(sequence).where(n < 5)
    .project<number>(refql::into<^^number::n>(n + 1));

auto series = refql::with(sequence.recursive(seed, step),
    refql::select(sequence).order_by(n.ascending()).project(n));
```

`recursive(seed, step)` uses `UNION ALL`. For duplicate elimination use
`recursive(refql::union_distinct(seed, step))`. The explicit `union_all`
form also works. The portable recursive step is a plain SELECT with no
grouping, aggregates, windows, compound queries, ordering or paging.
The application must provide a termination condition. A cycle that keeps
producing new rows can run indefinitely.

## Window results

Append `.over(spec)` to each function. These expressions belong in
projections. Use a CTE to sort or filter on their results. In grouped
queries, window fields must be grouping keys. To operate on aggregate
results, first project them into a CTE.

| Function | Output |
|---|---|
| `row_number()`, `rank()`, `dense_rank()`, `ntile(buckets)` | `std::int64_t` |
| `percent_rank()`, `cume_dist()` | `double` |
| `lag(field, offset)`, `lead(field, offset)` | Optional field value, default offset 1 |
| `first_value(field)`, `last_value(field)`, `nth_value(field, n)` | Optional field value in the frame |
| `count()`, `count(field)`, `min`, `max`, `sum`, `avg` | [Existing checked aggregate types](AGGREGATES.md) |

Optional values have a single optional layer. A missing neighbor and a
NULL neighbor both produce an empty optional. Use nonnegative offsets
for lag and lead, positive bucket counts and one-based positions for
`nth_value`. These arguments must fit signed 32 bits. Distinct window
aggregates are outside the portable set.

## Computed window inputs

Window arguments, partition keys and sort expressions accept
[scalar expressions](RELATIONAL_QUERIES.md#scalar-expressions). Apply
`.filter(...)` before `.over(...)` to select which rows contribute to an
aggregate while keeping every output row.

```cpp
auto by_region = refql::window().partition_by(shop % 10)
    .order_by(id.ascending());
auto previous = refql::lag(amount + 1).over(by_region);
auto running = refql::sum(amount + 1).filter(amount > 0).over(
    by_region.rows_between(refql::unbounded_preceding, refql::current_row));
auto q = refql::select<sale>().order_by(id.ascending())
    .project(id, previous, running);
```

Use the same expressions with `dynamic_window(q)`, including runtime
fields checked by `resolve_as<T>`. Window argument values bind before
partition and ordering operands, then frame offsets. Prepared execution
checks these programs and the sort directions. To window the results
of a computed grouping, project the keys and aggregates into a CTE first.

## Frames

```cpp
auto chronological = refql::window().partition_by(shop).order_by(id.ascending());
auto moving = chronological.rows_between(refql::preceding(6), refql::current_row);
auto rolling = refql::select<sale>()
    .project(id, refql::avg(amount).over(moving));
```

An explicit `ROWS` frame includes both endpoints. Choose
`unbounded_preceding`, `preceding(n)`, `current_row`, `following(n)` or
`unbounded_following`. Runtime distances must fit nonnegative signed
64 bits. Invalid or reversed boundaries fail before execution. Frames
apply to aggregates and first, last and nth value. Ranking functions,
lag and lead reject explicit frames. Without an explicit frame, an
ordered aggregate includes peers through the current ordering value.
For the last value of the entire partition, specify both unbounded
endpoints. `RANGE`, `GROUPS` and `EXCLUDE` are deferred.

## Runtime selection

A dynamic specification owns resolved indexes and directions. Build it
against the input scope after adding joins. Named dynamic builders mutate
in place. Passing one to `over` captures the current specification.

```cpp
auto q = refql::dynamic_select<sale>();
auto department = q.resolve("shop");
auto value = q.resolve("amount");
if (department && value) {
    auto w = refql::dynamic_window(q);
    w.partition_by(*department).order_by(value->descending(), id.ascending());
    auto query = q.project(id, refql::row_number().over(w));
    auto result = refql::execute(db, query);
}
```

A range of resolved fields followed by window expressions in `project`
produces a checked projection. Each result tuple starts with one owning
`dynamic_row` followed by the typed window results. The same layout
works with `group_keys` in a runtime group. To choose a function's input
at runtime, use the resolved field's [typed visitor](RELATIONAL_QUERIES.md#expressions).

## Execution

Both builders support eager reads, streams and [prepared reuse](PREPARED_SELECT.md).
Borrowed callbacks use typed output. Batch reads use runtime field-only
projections, including projections from a CTE containing windows.
Definitions bind once each in declaration order, followed by the body.
Within each SELECT, function arguments and frame offsets bind in
projection order before filters and paging. The prepared operation
checks the entire tree before rebinding. Changing a distance is allowed.
Changing the frame kind, runtime ordering, partition fields or an inner
query's structure requires a matching prepared operation.

The [benchmark](../benchmarks/analytics.cpp) checks the expected output
before measuring each case. Run `./dev sqlite benchmark-analytics` or
`./dev postgres benchmark-analytics`.

## Measurements

Median wall time in microseconds per eager query over seven randomized,
interleaved repetitions in a GCC 16.2 Release build. SQLite 3.46.1 used
an in-memory database. PostgreSQL 17.12 used the local disposable server.
The fixture has 1,000 rows across ten equally sized groups. Setup,
query construction and initial preparation for reuse are outside the
timer. Each iteration includes binding, database execution and decoding
the result vector.

| Workload | SQLite once | SQLite prepared | PostgreSQL once | PostgreSQL prepared |
|---|---:|---:|---:|---:|
| Plain ordered IDs | 88.1 | 86.3 | 279.4 | 242.8 |
| Same IDs through a CTE | 90.6 | 84.8 | 288.4 | 251.9 |
| Recursive sequence, 1 to 1,000 | 315.7 | 328.3 | 515.3 | 483.2 |
| Rolling two-row sum per group | 851.2 | 846.2 | 862.0 | 762.3 |
| First three IDs per group, typed | 569.7 | 577.1 | 336.8 | 266.1 |
| First three IDs per group, dynamic | 648.0 | 554.7 | 325.8 | 265.8 |

The ranking cases return 30 rows. All other cases return 1,000. The
plain and CTE one-shot times differed by about 3% on both engines,
within run-to-run variation. For ranking, PostgreSQL prepared reuse
reduced the median by about 21% for typed input and 18% for dynamic
input. SQLite results varied with the case. The one-shot dynamic
ranking case had a 9% coefficient of variation. Treat these numbers
as local observations. The runner writes raw samples to
`build/docker/<backend>-gcc-16.2/tools/benchmark-analytics/analytics.json`.

## Comparing algorithms on 100,000 rows

Run the [comparison](../benchmarks/analytics_compare.cpp) separately on each backend.

```sh
./dev sqlite benchmark-analytics-compare
./dev postgres benchmark-analytics-compare
```

The fixture contains 100,000 events, with 100 events per team across
1,000 teams. IDs start at one and cycle through the teams. A seeded
Mersenne Twister generates scores from 0 to 999, including ties. Each
event also belongs to a binary tree with parent ID `id / 2` and zero
marking the root's missing parent. The primary key is `id`. All strategies
have access to the same indexes on `(team, id, points)`,
`(team, points DESC, id)` and `(parent, id)`.

| Task | CTE or window | Conventional SQL | C++ after a projected SELECT |
|---|---|---|---|
| Teams above 50,000 points, 525 IDs | Filter grouped totals in an outer query | `GROUP BY` and `HAVING` | Accumulate in an array indexed by team |
| Current plus previous score within team, 100,000 pairs | `SUM` over a two-row frame | Correlated lookup of the preceding ID in the team | Keep the previous score while reading rows ordered by team and ID |
| Top three per team, 3,000 IDs | Rank in a CTE with `ROW_NUMBER`, then filter | Three grouped queries joined with `UNION ALL`, each looking up one place per team by score and ID | Keep three candidates per team and sort the winning IDs |
| Depth from root, 100,000 pairs | Recursive `UNION ALL` following parent links | Omitted | Replace parents with depths in ID order |

Ranking breaks ties by lowest ID. The conventional lookup assumes at
least three entries per team. The tree comparison uses C++ as its only
baseline. Its one-pass algorithm takes advantage of dense IDs with each
parent appearing before its children. The recursive CTE needs no such
ordering. A fixed chain of self joins would require a known depth limit.

Each case checks every output value and its position before timing.
The first three tasks use conventional SQL as the reference. Tree
depths are checked independently against the bit width of each ID.
Handwritten subqueries use ordinary, unmaterialized views so all cases
use the same refql prepared SELECT and eager decoding path.

Each interval includes execution, result transfer, decoding, any C++
computation and result destruction. C++ reads all 100,000 input rows
on every iteration. SQL returns only the final rows. Fixture loading,
index creation, `ANALYZE`, preparation and validation are outside the
timer. Reads take place in the same transaction that loaded the data.
Results describe a warm, local workload. A remote server, different
indexes or cached application data can change the comparison.

### Median wall time

Milliseconds per complete result over seven randomly interleaved repetitions
on a Core i5-12600K with GCC 16.2 Release, SQLite 3.46.1 in memory and
PostgreSQL 17.12 over loopback. Lower is faster.

| Backend | Task | CTE or window | Conventional SQL | C++ including fetch |
|---|---|---:|---:|---:|
| SQLite | Totals | 7.54 | 7.70 | 11.74 |
| SQLite | Rolling sum | 66.96 | 44.35 | 15.73 |
| SQLite | Top three | 44.34 | 13.15 | 16.59 |
| SQLite | Tree depth | 82.91 | — | 14.63 |
| PostgreSQL | Totals | 14.26 | 13.24 | 21.53 |
| PostgreSQL | Rolling sum | 79.89 | 245.89 | 45.56 |
| PostgreSQL | Top three | 24.70 | 39.76 | 29.18 |
| PostgreSQL | Tree depth | 112.92 | — | 25.11 |

Both SQL forms for grouped totals beat fetching all the input rows.
The gap between those SQL forms was small relative to run-to-run
variation. For top three, SQLite favored indexed lookups while PostgreSQL
favored the window query. For rolling sums and tree depth all strategies
return 100,000 rows, and a single C++ pass was fastest on both backends.
Wall-time coefficients of variation ranged from 0.9% to 14.6%.

Raw samples and build details are in `analytics_compare.json` and
`environment.json` under
`build/docker/<backend>-gcc-16.2/tools/benchmark-analytics-compare/`.
