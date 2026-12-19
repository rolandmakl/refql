# Runtime-selected projections (M7b)

For [joined queries](JOINED_QUERIES.md), use `query.resolve(source, name)`
and `row.get(qualified_column)` to distinguish repeated fields. The
following single-source API keeps the entity as its only type parameter
at the call site.

Both [typed](QUERY.md) and [dynamic](DYNAMIC.md) builders accept a selection
of `dynamic_field<T>` objects. Choose fields at runtime and keep the result
type fixed as `refql::result<std::vector<refql::dynamic_row<T>>>`.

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
            return std::unexpected(field.error());
        selection.push_back(*field);
    }

    auto base = refql::select<player>().where(refql::field<^^player::id> == 1);
    auto query = base.project(selection);
    if (!query)
        return std::unexpected(query.error());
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

A lookup takes linear time in the selected width. Each variant reserves
space for its largest alternative plus bookkeeping. Use [typed projections](PROJECTIONS.md)
when output columns are known at compile time.

See the [SQLite tests](../tests/query/dynamic_projection.cpp), [negative
compilation cases](../tests/query/invalid.cpp) and [independent backend](../tests/query/dispatch.cpp).
