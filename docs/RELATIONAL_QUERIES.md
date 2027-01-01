# Relational queries and writes

Include `<refql/query.hpp>` and the backend header. See the [shared
tests](../tests/shared/relational.hpp) for complete examples on both engines.

## Expressions

```cpp
struct product
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"on hand"}]] int units;
    int floor;
    [[=refql::unique{}]] std::string name;
};

constexpr auto id = refql::field<^^product::id>;
constexpr auto units = refql::field<^^product::units>;
constexpr auto threshold = refql::field<^^product::floor>;
constexpr auto name = refql::field<^^product::name>;

auto stock = refql::select<product>()
    .where(units > threshold && id.between(1, 100))
    .where(name.contains("10%"))
    .order_by(id.ascending())
    .project(name, units - threshold);

auto rows = refql::execute(db, stock);
```

Field comparisons require matching underlying types. SQL NULL produces
unknown in ordinary comparisons. Use `is_null()` to test for absence.
`between` includes both bounds. `like` accepts a pattern with `%` and `_`
wildcards and `!` as the escape character. `contains`, `starts_with` and
`ends_with` escape all three characters in their input. The database
determines case sensitivity and collation.

A numeric projection or assignment can combine a field with a compatible
value or another field using `+`, `-`, `*` or `/`. The result keeps the
field's numeric type and becomes nullable if either operand can be NULL.
Integer division truncates toward zero. Arithmetic can fail on overflow,
invalid stored values or division by zero. SQLite checks the mapped
domain with a direct-only function, including exact representability for
`float`. SQLite stored views cannot use those expressions.

Use `.distinct()` for distinct output rows and `refql::count_distinct(name)`
for a count of distinct non-NULL values. Include every ordering expression
in a distinct projection. Runtime builders can toggle `.distinct(bool)`.
A resolved field supports comparisons with other resolved fields, text
predicates, ranges and `count_distinct`. Check each result before use.

```cpp
auto q = refql::dynamic_select<product>();
auto supply = q.resolve("on hand");
auto minimum = q.resolve("floor");
if (supply && minimum) {
    auto above = supply->greater(*minimum);
    if (above)
        q.where(std::move(*above));
}
```

A resolved field's `visit<R>` can pass its typed token to a constrained
callback returning `result<R>`. An unsupported field returns an error.
This lets runtime choices participate in calculations with the usual
compile-time operand checks. For example, given a resolved `rhs`,

```cpp
auto edit = refql::dynamic_update<product>();
auto status = rhs.visit<void>([&](auto f) requires requires { units + f; } {
    return edit.set("on hand", units + f);
});
```

## Nested arithmetic

Both SELECT builders accept nested numeric projections. Using the
`product` fields above, calculate the number of complete packs available
above a reserve and the number of loose units.

```cpp
auto available = units - threshold;
auto packs = available / 12;
auto loose = available % 12;
auto inventory = refql::select<product>().where(units >= threshold)
    .project(name, packs, loose);
auto rows = refql::execute(db, inventory);
```

Fields and subexpressions must share an underlying numeric C++ type.
Bound values follow the usual non-narrowing operand rules. Either side
can be a value, as in `100 - (units + 5)`. Unary minus requires a signed
integer or floating-point expression. Remainder requires integers.
Division of integers truncates toward zero. NULL propagates through
arithmetic. Any nullable leaf makes the result optional, including a
required column on the unmatched side of a left join.

A range error in an intermediate operation can fail the query even if
the final value would fit. Both backends reject division or remainder by
zero for non-NULL inputs. Existing backend floating-point rules still
apply. Keep deeply nested expressions within the database's parser limits.

### Runtime field names

When you know the expected type, use `resolve_as<T>` on either SELECT
builder. It checks the persisted name, exact numeric, text or Boolean type and effective
nullability. Use `resolve_as<std::optional<int>>` for a nullable integer.
Joined queries can pass a source token or source index before the name.

```cpp
auto q = refql::dynamic_select<product>();
auto supply = q.resolve_as<int>("on hand");
auto reserve = q.resolve_as<int>("floor");
if (supply && reserve) {
    auto packs = (*supply - *reserve) / 12;
    auto rows = refql::execute(db, q.project(name, packs));
}
```

When field types are also runtime choices, `add`, `subtract`, `multiply`,
`divide`, `modulo` and `negate` return checked results. Use `as<T>()`
to check the final type before projection. Neither `as` nor `resolve_as`
converts the database value. Here `require` unwraps a successful result
as in the [integration tests](../tests/query/arithmetic.cpp).

```cpp
auto supply = require(q.resolve("on hand"));
auto reserve = require(q.resolve("floor"));
auto available = require(supply.subtract(reserve));
auto packs = require(available.divide(12));
auto output = require(packs.as<int>());
auto query = q.project(name, output);
```

The same expression works in a scalar, tuple or named `into` projection.
A runtime list of selected fields may precede the computed values. Its
dynamic row occupies the first tuple element. Prepared queries can rebind
values while preserving operators and source columns. Caller-owned
[PMR resources](PMR.md) control result allocation. The expression owns
its operands independently.

## Scalar expressions

Use the same expression in a SELECT filter, projection or ordering. This
example calculates the selling price of a line item. The reflected `sale`
has integer `units`, a `double` price and an optional `double` discount.
The discount is a fraction. The [shared tests](../tests/query/scalar.cpp)
include the full record and an equivalent SQL view.

```cpp
constexpr auto units = refql::field<^^sale::units>;
constexpr auto price = refql::field<^^sale::price>;
constexpr auto discount = refql::field<^^sale::discount>;
auto total = price * refql::cast<double>(units)
           * (1.0 - refql::coalesce(discount, 0.0));
auto label = refql::case_when(units >= 10, "bulk")
    .when(total >= 25.0, "standard").otherwise("sample");

auto q = refql::select<sale>().where(total >= 10.0)
    .order_by(total.descending()).project(label, total);
auto rows = refql::execute(db, q);
```

The row type is `std::tuple<std::string, double>`. The discount fallback
makes the total required. Reusing `total` emits the calculation and its
bound operands at each use. Expressions own string operands, including
those supplied as views. Prepared queries can rebind the values while
keeping the same fields, functions, branch structure and sort directions.

A runtime field name can enter the same functions once its type has
been checked. Both builders accept ordinary predicates, computed
comparisons and combinations with `&&`, `||` and `!`.

```cpp
auto q = refql::dynamic_select<sale>();
auto alias = require(q.resolve_as<std::optional<std::string>>("alias"));
auto name = require(q.resolve_as<std::string>("name"));
auto display = refql::upper(refql::trim(refql::coalesce(alias, name)));
q.where((refql::length(display) > std::int64_t{0}) && (units > 0));
q.order_by(display.ascending());
auto rows = refql::execute(db, q.project(display, total));
```

| Function | Result and behavior |
|---|---|
| `coalesce(a, b, ...)` | First non-NULL input. Optional only when all inputs can be NULL. |
| `nullif(a, b)` | Optional first input, NULL on equality. For example, `units / refql::nullif(units, 0)` yields NULL for zero units. |
| `case_when(test, value).when(...).otherwise(fallback)` | First branch whose test is true. NULL tests fall through. Omitting `otherwise` or including a nullable result makes the output optional. |
| `cast<T>(value)` | Numeric conversion. Floating-point to integer truncates toward zero. Out-of-range integers fail. Conversion to a floating-point type can lose precision. |
| `lower`, `upper`, `trim`, `concat`, `replace`, `substring(text, start[, count])` | Text. Use one-based positive positions and nonnegative lengths for portable substring behavior. Concatenation propagates NULL. |
| `length(text)` | Character count as `std::int64_t`. |
| `abs(value)` | Same numeric type, subject to range checks. |
| `round(value[, digits])`, `floor(value)`, `ceil(value)` | Same floating-point type. The default scale for rounding is zero. |

Use compatible branch and fallback types. A runtime arithmetic expression
can use `expr.cast<double>()` before `as<double>()`. Each returns a result
that needs checking. Casts preserve nullability. SQL comparisons propagate
NULL, so use `.is_null()` and `.is_not_null()` on computed values to test
for absence. WHERE retains only true rows. Ordering places NULLs first
ascending and last descending.

Text case rules and rounding follow the engine. SQLite's built-in case
conversion covers ASCII and its rounding scale is limited to 0 through
30. PostgreSQL uses its database locale for case conversion and the
numeric type for decimal rounding. Use a consistent input domain where
those differences matter.

See [computed grouping](GROUPING.md#computed-keys-and-having),
[filtered aggregates](AGGREGATES.md#computed-inputs-and-filters) and
[window functions](ANALYTICS.md#computed-window-inputs) for more uses.
Computed ordering is unavailable with DISTINCT or keyset pagination.
For assignments and returned values see [computed writes](#computed-writes).

## Running computed queries

The [catalog example](../examples/expressions/main.cpp) uses one search
function for a reflected title and a checked runtime column. Run it with
`./dev sqlite examples` or `./dev postgres examples`. Once the builder
has checked the column, the projection determines the result type on
either backend. A dynamic filter or a runtime-selected input can still
produce a fixed output type.

| Goal | API and lifetime |
|---|---|
| Keep the rows | `execute(db, q)` returns owning results. Pass `refql::pmr::memory_resource{arena}` last for [PMR storage](PMR.md). |
| Repeat the calculation with new operands | `prepare_select(db, q)` checks the structure. Its handle accepts `execute(q)`, `stream(q)` and, for fixed output, `for_each_view(q, fn)`. |
| Process rows incrementally | [Stream](STREAMING.md) owning rows. Check both the open result and each call to `next()` for errors. |
| Inspect calculated text without copying it | [Borrowed callbacks](BORROWED_VIEWS.md) can read a fixed projection. Call `refql::own(row)` inside the callback to retain a value. |
| Return a list of columns chosen at runtime | Use `execute_batch` for a runtime column list with computed filters or ordering. For a runtime prefix followed by typed expressions, use ordinary execution or streaming. |
| Move work to another thread | [Async workers](ASYNC.md#prepared-operations) accept owning queries and prepared commands. Bounded streams deliver owning rows. |

A prepared query can change a suffix or a threshold. Changing the source
of a calculation, its operators or a window specification can change the
SQL even when the query's C++ type stays the same. A shape mismatch fails
before binding and leaves the plan reusable. Use a separate plan for
each shape.

Workers snapshot the query on submission. A caller-supplied memory resource
must outlive outstanding jobs, streams and all results allocated from it.
Choose a thread-safe resource such as `std::pmr::synchronized_pool_resource`
when allocation and destruction can overlap across threads. See the
[shared execution tests](../tests/query/expression_modes.cpp) and
[performance comparison](BENCHMARKS.md#m25-composable-expressions).

## Cardinality and composition

- `exists(db, query)` returns `result<bool>` and runs a database existence test.
- `first(db, query)` and `one(db, query)` return an optional owning row inside
  `result`. Both return an empty optional on zero rows. `one` reports an
  error on a second row. Both respect existing paging. Specify an order
  for a deterministic first row. Closing a PostgreSQL stream early still
  drains the outstanding results.

```cpp
struct shipment { int id; int item; };
constexpr auto item = refql::field<^^shipment::item>;

auto products = refql::select<product>().where(units > 0).project(id);
auto shipments = refql::dynamic_select<shipment>().where(item > 1);
auto shipped = refql::where_exists(products, shipments, id, item);
auto missing = refql::where_not_exists(products, shipments, id, item);
auto listed = refql::where_in(products, id, shipments.project(item));
auto combined = refql::union_all(shipped, missing);
```

Build each branch, including its projection, before combining it.
`where_exists` and `where_not_exists` accept an optional pair of
equal-typed fields or expressions for equality correlation. Each operand
belongs to its own branch. For example, if shipment numbers use an offset,
`refql::where_exists(products, shipments, id + offset, item)` matches the
adjusted product number. `where_in(products, id + offset, shipments.project(item))`
accepts the same outer expression and a compatible scalar subquery.
SQL equality leaves NULL unmatched. Use `resolve_as<int>` to check a
runtime column before composing an expression. Passing plain resolved
fields returns a checked result. Apply correlations to individual set
branches. Qualify ambiguous sources as
in [joins](JOINS.md). Explicit `inner_join` and `left_join` accept a
field comparison such as `id == item` in place of a relationship. A
runtime join can take two persisted names and a comparison operator,
with equality as the default. The first field belongs to an existing
source and the second to the incoming source.

`union_all` retains duplicates. `union_distinct`, `intersect` and `except`
use set semantics. Branches must produce the same result type and compatible
output order. Runtime row projections must select the same fields in the
same order. Branch ordering and paging stay local. The final set has no
ordering guarantee. Composition owns the branches, performs no I/O and
binds complete branches left to right. Within a branch, projection values
precede predicates, HAVING and paging. Correlation operands bind after
both branches, outer expression first.

## Writing rows

```cpp
auto reserve = refql::update<product>()
    .set(units, units - 1).where(id == 7 && units > 0)
    .returning(id, units);
auto changed = refql::execute(db, reserve);

auto save = refql::upsert(product{7, 10, 2, "A"}).returning(id);
auto saved = refql::execute(db, save);
```

[Partial inserts](DEFAULTS.md) use `insert<T>().set(field, value)` or
`dynamic_insert<T>()`. Use `.omit(field, ...)` on a record command to
request database defaults.

The command form `insert(record)` leaves the existing `insert(db, record)`
key API unchanged. `upsert(record)` targets a supplied primary key.
Use `upsert(record, name)` or checked `dynamic_upsert(record, "name")` for
a supplied unique column, including on tables with a generated primary
key. Conflicts update supplied non-key fields other than the conflict
target. [Custom conflict actions](#conditional-upserts) can restrict or replace
that update. `.do_nothing()` skips the conflicting row. Other constraint
violations propagate normally. NULL uniqueness follows the database.
For a [composite conflict target](COMPOSITE_KEYS.md#upsert), pass each
typed field or a range of runtime names or resolved fields in declared order.

```cpp
struct archive
{
    [[=refql::primary_key{.generated = true}]] std::int64_t key;
    int amount;
    std::string label;
};

auto copy = refql::insert_select<archive>(
    refql::select<product>().where(units > 0).project(units, name));
auto copied = refql::execute(db, copy);
```

`insert_select<T>(query)` maps projection positions to non-generated
members in declaration order. Pass target field tokens after the query
to specify another order. `dynamic_insert_select<T>(query, fields)`
accepts a range of resolved destinations and checks runtime projections.
Supply every required column exactly once. Explicit targets may omit defaulted columns. Optional destinations can
accept required values. Nullable inputs require optional destinations.
The database copies data directly in one statement, bypassing C++ decoding
and rebinding. Source and destination need compatible storage.

Commands return affected counts by default. Insert commands, updates and
erases accept `.returning(field, ...)`, `.returning<Record>()` or checked
runtime field selection. Results are eager, owning vectors with no
guaranteed row order. Skipped rows produce no output. Use an explicit
transaction if a decoding failure must allow rollback. No command opens
a transaction or retries a failed write.

## Conditional upserts

Suppose a delivery adds to stock. The first delivery inserts a product.
Later deliveries should add their quantities without replacing the name
or the reorder threshold. Use the [product mapping](#expressions) above.

```cpp
auto delivery = [](product incoming) {
    return refql::upsert(std::move(incoming))
        .set(units, units + refql::excluded(units))
        .where(refql::excluded(units) > 0)
        .returning(id, units);
};
auto plan = refql::prepare_insert(db, delivery({7, 5, 2, "A"}));
if (plan) {
    auto first = plan->execute(delivery({7, 5, 2, "A"}));
    auto next = plan->execute(delivery({7, 3, 2, "A"}));
}
```

Starting with an empty table, successful executions return `(7, 5)` then
`(7, 8)`. Each execution uses one statement. The database evaluates the
addition against the stored value. The application never fetches it first.

- Ordinary fields read the row before the update. `refql::excluded(field)`
  reads the proposed row in the conflict action. All assignments see the
  same two inputs. The first `.set()` replaces the automatic assignment
  list. Only explicitly assigned columns change.
- With `.where()` alone, the automatic assignments still apply. Multiple
  filters combine with AND. False or NULL skips the update, yielding an
  affected count of zero or an empty RETURNING result. **The predicate
  does not guard a fresh insert.** Validate unconditional requirements
  separately.
- A version check should also update the stored version. For example,
  use `.set(revision, refql::excluded(revision))` together with
  `.where(revision < refql::excluded(revision))`.
- Conflict expressions are row-local. RETURNING reads the written row.
  Primary keys, generated columns and conflict targets cannot be assigned.
  Duplicate assignments and combining `.do_nothing()` with an update
  action are errors. An update condition needs at least one writable column.

### Runtime conflict actions

`dynamic_upsert(record)` uses the supplied primary key. For a runtime
conflict target, check the result of `dynamic_upsert(record, name)` or
pass a range for a composite key. You can also call `.dynamic()` on a
typed upsert to keep its existing assignments and conditions.

```cpp
auto receive(auto& db, product incoming, std::string_view column)
    -> refql::result<std::int64_t>
{
    auto q = refql::dynamic_upsert(std::move(incoming));
    auto current = q.resolve_as<int>(column);
    if (!current) return refql::unexpected(current.error());
    auto proposed = q.resolve_excluded_as<int>(column);
    if (!proposed) return refql::unexpected(proposed.error());
    auto assigned = q.set(column, *current + *proposed);
    if (!assigned) return refql::unexpected(assigned.error());
    q.where(*proposed > 0);
    return refql::execute(db, q);
}
```

Use the persisted name `"on hand"` for this example. For runtime field
tokens, `q.resolve(name)` and `q.resolve_excluded(name)` distinguish the
two rows. Named dynamic builders change in place. Check each runtime
assignment result. An invalid assignment also prevents subsequent
execution and preparation. Typed chains return a new command.

Parameters bind in record, assignment, condition and RETURNING order.
Prepared execution checks the conflict key, destinations, source fields,
operators and predicate structure before rebinding. Typed and dynamic
upserts with the same shape and projection type can share a plan. The same commands
work with async workers and caller-owned PMR results. See the
[shared tests](../tests/query/upsert.cpp) and the [comparison with handwritten SQL](BENCHMARKS.md#m26-conditional-upserts).

## Computed writes

This example adjusts the stock for one product and returns its name
and remaining stock above the threshold in the same statement.

```cpp
auto restock = [](int key, int received, int reserved) {
    return refql::update<product>()
        .set(units, (units + received) - reserved)
        .where(id == key)
        .returning(refql::upper(name), units - threshold);
};
auto plan = refql::prepare_update(db, restock(1, 12, 2));
if (plan) {
    auto changed = plan->execute(restock(3, 24, 4));
}
```

All assignments read the original row. Match the destination's underlying
type and use `coalesce` when a nullable input feeds a required field. A
dynamic builder can use `q.resolve_as<int>("on hand")` as a checked input
and `q.set("on hand", expression)` as a checked destination. Check both
results. A failed runtime assignment invalidates that builder.

INSERT, upsert and UPDATE return values from the written row. DELETE uses
the removed row. A single computed output yields a scalar per row. Several
outputs yield tuples. For a record, use
`.returning<R>(refql::into<^^R::member>(expression), ...)`. A checked
`.returning(fields, expression)` takes a range of resolved columns and
yields a dynamic row followed by the typed result in each tuple.
Keep RETURNING local to the target row. Aggregates, windows and correlated
subqueries are excluded. [Relationship counts](RELATIONSHIP_PREDICATES.md#counting-projecting-and-ordering)
can feed SET.

Use `refql::prepare_insert(db, command)` for `insert(record)`, `upsert` or
`insert_select`, with or without RETURNING. The existing
`prepare_insert<T>(db)` remains available for [record CRUD](CRUD.md).
On reuse, supply the same command type and structure, including destination
columns, conflict action, source clauses and output expressions. A changed
value binds again. A changed runtime field fails before writing. To allocate
owning results from a caller-owned arena, pass `refql::pmr::memory_resource{arena}`
after the command to `execute`. Keep the resource alive through destruction
of the results. See the [examples tested on both engines](../tests/query/expression_writes.cpp).
