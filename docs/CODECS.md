# SQLite value codecs (M2)

Include `<refql/sqlite.hpp>` and link `refql::sqlite`. The two free functions
use the [M1 driver](SQLITE.md) and its index conventions. Parameters start at
1 and columns at 0. No entity declarations or reflection flags are needed.

```cpp
#include <refql/sqlite.hpp>
#include <optional>
#include <string>

using namespace refql::sqlite;

refql::result<std::optional<std::string>>
echo(connection& db, const std::optional<std::string>& input)
{
    auto stmt = db.prepare("SELECT ?");
    if (!stmt)
        return refql::unexpected(stmt.error());
    if (auto bound = bind_value(*stmt, 1, input); !bound)
        return refql::unexpected(bound.error());

    auto row = stmt->step();
    if (!row)
        return refql::unexpected(row.error());
    // SELECT ? always returns one row, even when the value is NULL.
    return read_value<std::optional<std::string>>(row->value(), 0);
}
```

The decoded string survives statement destruction. Passing an empty string
returns an engaged optional containing an empty string. Passing `std::nullopt`
returns a successful result containing a disengaged optional. In a query that
can return zero rows, check the optional returned by `step()` separately before
accessing its row.

## Representations

| C++ type | SQLite storage | Contract |
|---|---|---|
| Signed and unsigned integer types, including `int8_t` and `uint8_t` | INTEGER | Values must fit both SQLite's signed 64-bit range on bind and the requested C++ type on read. Plain `char` and Unicode character types have no default codec. |
| `refql::decimal<S>`, `refql::money<Tag, S>` | INTEGER | Signed coefficient in the [declared scale](DECIMALS.md#storage-and-schema). |
| `bool` | INTEGER | Only 0 and 1 are valid. |
| `float`, `double` | REAL | Finite only. A REAL must be exactly representable in the requested type. For example, 0.1 stored as a double fails a float read, while a bound `0.1f` round-trips. |
| `std::string` | TEXT | Sized UTF-8 bytes including embedded NUL. The caller supplies valid UTF-8. No independent validation or normalization. |
| `std::vector<std::byte>` | BLOB | Preserves empty buffers and arbitrary byte values. |
| `std::chrono::sys_seconds` | INTEGER | Signed whole Unix seconds since 1970-01-01 00:00:00 UTC. Negative counts are supported. |
| `std::chrono::sys_days`, `sys_time<milliseconds>`, `sys_time<microseconds>` | INTEGER | Signed Unix ticks in the declared unit. See [temporal expressions](TEMPORAL.md). |
| `refql::time_of_day` | INTEGER | Microseconds since midnight, from zero through 24:00 inclusive. |
| Standard integer chrono durations from days through microseconds | INTEGER | Signed counts in the mapped unit. |
| `std::optional<T>` | T's storage or NULL | Exactly one nullable layer. A malformed non-NULL value still fails. |

Reads check the actual SQLite storage class after any affinity conversion by
the database. For example, a TEXT value containing digits fails an integer
read. Non-optional codecs reject NULL. SQLite copies bound strings and bytes
during the call. Reads allocate owning buffers as needed. For borrowed reads,
use the driver's `row.text()` and `row.blob()` directly. Their nullable
counterparts borrow bytes for the same lifetime. Built-in optional codecs
check NULL and the storage class together, then use the same conversion
as a required value. Every row is checked independently.

## Extending the set of types

Specialize `refql::sqlite::codec<T>` in a header visible before the first use.
The [tested priority enum example](../tests/sqlite/custom_codec.cpp) maps values
to explicit codes 10 and 20, checks unknown codes and also works inside
`std::optional`. Provide these three members.

- `static constexpr storage_class storage` declares the non-NULL representation.
- `static result<void> bind(statement&, int, const T&)` binds one value.
  Small types can be passed by value.
- `static result<T> read(const row_view&, int)` returns an owning value.

The C++20 `codable<T>` concept checks these expressions at compile time. It
keeps unsupported types out of overload resolution without a C++17 detection
trait. The specialization must enforce its own semantic rules at runtime.
Delegate to existing codecs for storage checks. Use `codec_error(message)`
for invalid domain values. It reports `SQLITE_MISMATCH` with operation
`codec`. Driver errors propagate unchanged.

For a custom type, the optional codec checks `is_null()` first and calls
the underlying codec only for non-NULL values.
`refql::expected::transform` wraps a successful read in an optional while
preserving any failure. No runtime type registry or intermediate value variant
is involved.

For custom values inside `where_has`, `where_missing` or `related_count`,
see [custom domain operands](RELATIONSHIP_PREDICATES.md#custom-domain-operands).
The example shares one conversion between the SQLite codec and relationship
filters and shows where to validate the input.
