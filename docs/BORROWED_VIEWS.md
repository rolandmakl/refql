# Borrowed SELECT results

Use `refql::for_each_view` to inspect one row at a time when the application
can consume text and binary data immediately. Like [stream](STREAMING.md),
this keeps a cursor open while it reads. Each callback sees string views and
byte spans into the current native row. **Their lifetime ends when the
callback returns.** Ordinary `execute` and `stream` still decode owning values.

## Reading a BLOB

Include `<refql/query.hpp>` and the backend header. If only a key and a
BLOB are needed, project just those fields. This example takes an application
function that consumes the ID and bytes synchronously.

```cpp
struct attachment
{
    [[=refql::primary_key{}]] int id;
    std::string filename;
    std::vector<std::byte> content;
    std::optional<std::string> comment;
};

refql::result<void> scan(auto& db, auto&& consume)
{
    auto q = refql::select<attachment>().project(
        refql::field<^^attachment::id>,
        refql::field<^^attachment::content>);
    return refql::for_each_view(db, q, [&](const auto& row) {
        const auto& [id, bytes] = row;
        return consume(id, bytes);
    });
}
```

The consumer can compute a hash and store the resulting number. Saving
the span itself would leave a dangling reference. Projecting one column
delivers the scalar directly, including an empty optional for a NULL row.

## Retaining selected rows

For a full record or named output, the compiler generates an ordinary
aggregate with the original C++ names of the persisted members. Use
`refql::own` inside the callback to retain a row or just one field.

```cpp
refql::result<std::vector<attachment>> keep_small(auto& db)
{
    std::vector<attachment> kept;
    auto q = refql::select<attachment>().order_by(refql::field<^^attachment::id>.ascending());
    auto status = refql::for_each_view(db, q, [&](const refql::view_t<attachment>& row) {
        if (row.content.size() <= 1024)
            kept.push_back(refql::own(row));
    });
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return kept;
}
```

| Declared column | Callback value | Result of `refql::own` |
|---|---|---|
| `std::string` | `std::string_view` | `std::string` |
| `std::vector<std::byte>` | `std::span<const std::byte>` | `std::vector<std::byte>` |
| [`refql::json`](JSON.md) | `refql::json_view` | `refql::json` |
| [`refql::jsonb`](JSON.md) | `refql::jsonb_view` | `refql::jsonb` |
| `std::optional<T>` | Optional transformed value | Optional owning value |
| Numbers, timestamps, custom codec types | Original checked value | Copy of that value |

An empty string or BLOB is distinct from NULL. Custom codecs still decode
their declared type, which may allocate. Copying an entire record with
`own` requires that its owning members can be copied into a default-created
record. Transient members take their usual defaults. `own` also accepts
scalar and tuple projections. Copying the generated aggregate directly
only copies the views.

## Queries and control flow

Typed and dynamic filters, joins and grouping can all use a fixed output
shape. Supported outputs include full entities, `project<R>()`, explicit
`into` bindings, typed scalars and tuples. For runtime-selected outputs,
use [dynamic rows or batches](DYNAMIC_PROJECTIONS.md). A runtime list of
fields cannot determine a C++ aggregate's member names and types.

A [prepared SELECT](PREPARED_SELECT.md) also offers
`plan->for_each_view(query, callback)` with the usual shape checks.
PostgreSQL also accepts [`postgres::chunked{n}`](STREAMING.md#postgresql-chunked-streaming)
after the callback. Borrowed text and bytes still expire when the callback returns.
The visitor runs synchronously as an lvalue with a const row. It can return

| Return type | Behavior |
|---|---|
| `void` | Continue |
| `bool` | Continue on true, stop successfully on false |
| `refql::result<void>` | Continue or report an application error |
| `refql::result<bool>` | Continue, stop or report an application error |

The outer call returns `refql::result<void>`. It closes the cursor on
exhaustion, early stop and errors. A failure during cleanup is reported
unless a previous operation already failed. Exceptions propagate after
RAII cleanup. Earlier callback side effects remain visible if a later
row fails. No transaction is started.

Use the connection serially. The active cursor blocks reuse of the same
prepared statement. PostgreSQL reserves the whole session and may block
while draining unread results on early exit. Copy values before queuing
work or handing it to another thread. See [lifetimes](LIFETIMES.md#borrowed-projections),
[tests](../tests/shared/views.hpp) and [measurements](VIEW_PERFORMANCE.md).
