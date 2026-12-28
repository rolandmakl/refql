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
equal-typed fields for equality correlation. `where_in` takes a scalar
subquery. Passing resolved fields returns a checked result. Apply
correlations to individual set branches. Qualify ambiguous sources as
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
precede predicates, HAVING and paging.

## Writing rows

```cpp
auto reserve = refql::update<product>()
    .set(units, units - 1).where(id == 7 && units > 0)
    .returning(id, units);
auto changed = refql::execute(db, reserve);

auto save = refql::upsert(product{7, 10, 2, "A"}).returning(id);
auto saved = refql::execute(db, save);
```

The command form `insert(record)` leaves the existing `insert(db, record)`
key API unchanged. `upsert(record)` targets a supplied primary key.
Use `upsert(record, name)` or checked `dynamic_upsert(record, "name")` for
a supplied unique column, including on tables with a generated primary
key. Conflicts update supplied non-key fields other than the conflict
target. `.do_nothing()` skips the conflicting row. Other constraint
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
Supply every required column exactly once. Optional destinations can
accept required values. Nullable inputs require optional destinations.
The database copies data directly in one statement, bypassing C++ decoding
and rebinding. Source and destination need compatible storage.

Commands return affected counts by default. Insert commands, updates and
erases accept `.returning(field, ...)`, `.returning<Record>()` or checked
runtime field selection. Results are eager, owning vectors with no
guaranteed row order. Skipped rows produce no output. Use an explicit
transaction if a decoding failure must allow rollback. No command opens
a transaction or retries a failed write.
