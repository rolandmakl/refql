# Runtime-selected projections (M7b)

For [joined queries](JOINED_QUERIES.md), use `query.resolve(source, name)`
and `row.get(qualified_column)` to distinguish repeated fields. The
following single-source API keeps the entity as its only type parameter
at the call site.

Both [typed](QUERY.md) and [dynamic](DYNAMIC.md) builders accept a selection
of `dynamic_field<T>` objects. For single-source queries, `execute()` returns
`refql::result<std::vector<refql::dynamic_row<T>>>`. The optional
[`execute_batch()`](#batch-execution) returns one owner for all rows.

Link `refql::sqlite_mapping` for this example. The caller supplies the
persisted names in display order. The returned rows own their values after
`search` returns.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct player
{
    int id;
    std::string name;
    std::optional<int> score;
};

refql::result<std::vector<refql::dynamic_row<player>>>
search(refql::sqlite::connection& db, const std::vector<std::string_view>& requested)
{
    using column = refql::dynamic_field<player>;
    std::vector<column> selection;
    for (auto name : requested) {
        auto field = column::resolve(name);
        if (!field)
            return refql::unexpected(field.error());
        selection.push_back(*field);
    }

    auto base = refql::select<player>().where(refql::field<^^player::id> == 1);
    auto query = base.project(selection);
    if (!query)
        return refql::unexpected(query.error());
    return refql::execute(db, *query);
}

int main()
{
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<player>(*db))
        return 1;
    if (!db->execute("INSERT INTO player VALUES (1,'Ada',NULL)"))
        return 1;

    auto rows = search(*db, {"score", "name"});
    if (!rows || rows->empty())
        return 1;
    const auto& row = rows->front();
    auto name = row.get<^^player::name>();
    auto score = row.get<^^player::score>();
    auto id = row.get<^^player::id>();
    if (!name || !score || score->has_value() || id)
        return 1;
    std::cout << *name << '\n';
}
```

This prints `Ada`. The name is present, the selected score is NULL and
the filter field `id` was omitted.

## Construction and validation

Resolve each name through `dynamic_field<T>::resolve`. This uses exact
persisted names including `column` overrides. Missing, transient and
ambiguous names fail at resolution. The compiler rejects raw names and
fields belonging to another entity in a projection.

Call `project` last. It accepts one or more resolved fields, a braced list,
or an input range of resolved fields. For example, `base.project(label, score)`
and `base.project(columns)` return a checked query. Test the result before
passing `*query` to `execute`. Empty and duplicate selections fail during
construction. Omitting `project` still requests the complete entity.

The builder consumes the range once and owns the ordered field indexes.
It copies an lvalue base query or moves an rvalue. Execution borrows the
selection for one synchronous [ADL request](BACKENDS.md). An invalid
database value fails the entire eager read. No partial vector is returned.
For [streaming](STREAMING.md), the result set copies the selection from a
named query or moves it from a disposable query after opening succeeds.
It reports a failed read during iteration. Already returned rows remain valid.

## Reading a row

| Operation | Return value |
|---|---|
| `row.size()` | Number of selected fields |
| `row.get<^^player::score>()` | `result<std::optional<int>>` |
| `row.get(selected_field)` | `result<dynamic_row<player>::value_type>` |
| `row.get_ref(field)` | Checked read-only reference wrapper for the typed value or runtime variant |
| `std::move(row).take(field)` | Checked owning value moved from the selected slot |
| `row.values()` | Borrowed read-only span of variants in request order |

Both `get` forms search the row by persisted index and return a copy.
Use `get_ref` on an lvalue and call `.get()` on the successful wrapper
to read without copying. The reference borrows the selected storage.
Moving, replacing or destroying the row invalidates the borrowing contract.
After `take`, the slot contains a moved-from value. Both accessors also
accept a reflected member as a template argument.
A missing selection returns an error. For a selected optional field, NULL
returns a successful empty optional. An incompatible database value or
NULL in a required field is a decoding error during execution.

Reflection generates a variant with one alternative per persisted member,
including repeated types and optional wrappers. In this example the
alternatives are `int`, `std::string` and `std::optional<int>`. For
`{"score", "name"}`, the first variant has index 2 and the second has
index 1. Use `value.index()` for field identity and `std::visit` for
type-based processing. Transient members occupy no index.

Each row owns a vector of selected values. Its lifetime is independent of
the input names, query, statement and connection. Copies require copyable
values. A typed `get` requires only that member to be copyable. A runtime
`get` copies the whole variant and requires every alternative to be copyable.
For inspection without copying, iterate `row.values()` on an lvalue.
Keep the row alive and avoid moving or replacing it while using the span.

An ordinary field lookup on an owning row takes linear time in the selected
width. Each variant reserves
space for its largest alternative plus bookkeeping. Use [typed projections](PROJECTIONS.md)
when output columns are known at compile time.

## Reusable positions

Resolve a frequently used position once with `query.projection.locate(field)`.
The checked slot carries the output offset and the identity of the selected
field. It survives the query and can be copied into a loop or cursor consumer.

```cpp
auto name = refql::field<^^player::name>;
auto slot = query.projection.locate(name);
if (!slot)
    return refql::unexpected(slot.error());
auto rows = refql::execute(db, query);
if (!rows)
    return refql::unexpected(rows.error());
for (const auto& row : *rows) {
    auto text = row.get_ref(*slot);
    if (!text)
        return refql::unexpected(text.error());
    std::cout << text->get() << '\n';
}
```

The compiler checks the scope and preserves the result type of a reflected
field, including left-join nullability. A slot located with a runtime
`dynamic_field` returns the full variant. A field absent from the projection
fails at `locate`. The owning row accepts a slot in `get`, `get_ref` and
`take`. It checks the saved offset and variant identity in constant time.
If the selection changed within the same scope, it searches by identity.
This prevents a stale position from silently reading a different column
of the same type. A slot from a different scope fails to compile.

## Batch execution

Use `execute_batch` for eager runtime field selections that will be processed
together. The following function uses the `player` definition above.

```cpp
refql::result<refql::dynamic_batch<player>>
scores(refql::sqlite::connection& db)
{
    auto base = refql::select<player>();
    auto score = base.resolve("score");
    auto name = base.resolve("name");
    if (!score)
        return refql::unexpected(score.error());
    if (!name)
        return refql::unexpected(name.error());
    auto query = base.project(*score, *name);
    if (!query)
        return refql::unexpected(query.error());
    return refql::execute_batch(db, *query);
}
```

The move-only batch owns its layout and decoded values. It can outlive
the query and the connection. A failed read discards the entire batch.
The same API handles joined runtime selections. Grouping keys, typed
projections and complete entities keep their existing execution APIs.

```cpp
auto rows = scores(db);
if (!rows)
    return refql::unexpected(rows.error());
for (auto row : *rows) {
    auto score = row.get<^^player::score>();
    if (score && *score)
        std::cout << **score << '\n';
}
if (!rows->empty()) {
    auto independent = (*rows)[0].own();
    // independent can outlive the batch.
}
```

Each iteration yields a read-only `dynamic_row_view`. Both the iterator
and view borrow the batch. Moving, replacing or destroying the batch
invalidates them and any borrowed references or spans. Keep the owner
alive. Views do not check for expiration. Indexing requires an index
less than `size()`. Name a view before calling `get_ref()`.

The batch stores one inverse map from field identity to output position,
so both field and slot reads are constant time. Views support `values()`,
`size()`, `get()` and `get_ref()`. A view can copy out an owning row with
`own()` if every variant alternative is copyable. For move-only payloads
use borrowed reads or choose `execute()` and `take()` to transfer ownership.
For bounded result memory use [streaming](STREAMING.md).

See the [SQLite tests](../tests/query/dynamic_projection.cpp), [negative
compilation cases](../tests/query/invalid.cpp) and [independent backend](../tests/query/dispatch.cpp).
