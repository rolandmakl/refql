# Handling errors

`refql::result<T>` is an alias for `refql::expected<T, refql::error>`.
The result carries either a value or a diagnostic. Check the result
before dereferencing. For a lookup there are three outcomes.

```cpp
auto result = refql::find<note>(db, key);
if (!result)
    return refql::unexpected(result.error());  // The operation failed.
if (!*result)
    return {};                              // Successful miss.
const note& saved = **result;              // Borrows from result.
```

This fragment belongs in a function returning `refql::result<void>`. The
[complete CRUD example](../examples/basic/main.cpp) also checks affected
counts. Zero affected rows is a successful result. A successful schema
inspection can still report drift. Check `report.valid()` and its issues.

## Portable expected values

Include `<refql/expected.hpp>` for generic `refql::expected<T, E>` and
`refql::unexpected<E>`, or `<refql/error.hpp>` for the library error and
`result<T>` alias. Both C++20 drivers and the C++26 reflection layer use
the same definition, including when a callback returns an error.

- Return a value for success, or `{}` for a successful `result<void>`.
  Return `refql::unexpected(err)` to propagate an error. Use
  `refql::unexpected(std::move(err))` to transfer ownership.
- Use `std::in_place` or `refql::unexpect` to construct the selected
  alternative directly. The payload lives inside the result object.
- Dereference and arrow access require success. Call `error()` only on
  failure. Checked `value()` throws `refql::bad_expected_access<E>` with
  the diagnostic. `value_or` and `error_or` return a value or fallback.
- `and_then` and `or_else` chain result-returning callbacks on success
  and failure respectively. `transform` and `transform_error` map the
  corresponding payload. Move the result when transferring a move-only
  value or error. A successful void result passes no argument.

**Upgrading from M16** requires rebuilding both drivers, mapping libraries
and consumers together. The underlying result type changed. Code returning
`std::unexpected` to a refql API must use `refql::unexpected`. Update
explicit type checks and exception handlers too. The standard and refql
types are distinct even when their sizes match. See the [contract
tests](../tests/cpp/portable_expected.cpp).

## Diagnostics

| Member | Interpretation |
|---|---|
| `operation` | The failing stage, such as prepare, bind or decode |
| `message` | Owning diagnostic text, potentially including sensitive server details |
| `code`, `extended_code` | SQLite primary and extended codes or PostgreSQL result status where available |
| `sqlstate` | PostgreSQL server SQLSTATE when supplied, empty otherwise |
| `details` | Optional owning backend data. Use [`postgres::diagnostics_of(error)`](POSTGRES_NATIVE.md#diagnostics-and-notices) for PostgreSQL |

A common validation or PostgreSQL client failure can carry `-1` with no
SQLSTATE. SQLite codec failures use SQLite diagnostics. Use structured
codes for decisions and treat messages as diagnostic text. For example,
the [PostgreSQL CRUD test](../tests/postgres/crud.cpp) checks `23505` for
a duplicate key. The code alone does not identify a backend.

## Where to check

- Invalid static field references and incompatible typed operands can
  prevent compilation. Runtime field resolution and projection creation
  return checked results. Negative or oversized paging inputs can fail at
  execution before SQL runs.
- `execute` returns an owning vector on success. A decode error stops
  collection. A stream can report an error after yielding earlier rows.
  Inspect every element, or check `next()` and the optional inside it.
- Explicit close can report a late server or cleanup failure. Destructors
  perform best-effort cleanup. A failed operation does not guarantee that
  a prior write was undone. Use explicit transactions and check commit.
- After an error stop the batch. Roll back an active failed transaction.
  A PostgreSQL transaction may be aborted. SQLite can end a transaction
  automatically. See [SQLite transactions](SQLITE.md#transactions) and
  [PostgreSQL ownership](POSTGRES.md#ownership-and-errors).
- The result channel covers reported library and database failures.
  Allocations and user-defined codecs can still throw C++ exceptions.

For code that propagates the first failure without repeated branching,
see the `and_then` chain in [the SQLite guide](SQLITE.md).
