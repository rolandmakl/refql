# Ungrouped aggregate expressions (M8b.1)

Pass aggregate expressions to `project` on a typed or dynamic query.
An ungrouped aggregate produces one summary row for the filtered input,
including an empty input. One expression gives a scalar. Several give a
tuple in selection order. Use `into` to assign them to a named record.

## Example

Link `refql::sqlite_mapping`. This example counts all matching readings,
counts the measured values and computes their average.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <cstdint>
#include <iostream>
#include <optional>

struct reading
{
    int station;
    std::optional<int> value;
};

struct summary
{
    std::int64_t rows;
    std::int64_t measured;
    std::optional<double> mean;
};

int main()
{
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<reading>(*db)
        || !db->execute("INSERT INTO reading VALUES (1,3),(1,NULL),(1,6),(2,9)"))
        return 1;

    constexpr auto value = refql::field<^^reading::value>;
    int station = 1;
    auto query = refql::select<reading>()
        .where(refql::field<^^reading::station> == station)
        .project<summary>(
            refql::into<^^summary::rows>(refql::count()),
            refql::into<^^summary::measured>(refql::count(value)),
            refql::into<^^summary::mean>(refql::avg(value)));

    auto results = refql::execute(*db, query);
    if (!results || results->size() != 1)
        return 1;
    const auto& row = results->front();
    std::cout << row.measured << " measured out of " << row.rows << '\n';
    if (row.mean)
        std::cout << "Mean " << *row.mean << '\n';
}
```

The program prints `2 measured out of 3` and `Mean 4.5`. For a station
with no rows, both counts are zero and `mean` is empty. For a station
with three NULLs, the counts are three and zero, and `mean` is still empty.

## Result types

Here `T` is the member type with any optional wrapper removed.

| Expression | Input | Result |
|---|---|---|
| `count()` | Rows after joins and filters | `std::int64_t` |
| `count(field)` | Non-NULL occurrences of any persisted field | `std::int64_t` |
| `min(field)`, `max(field)` | Numeric, `std::string` or `std::chrono::sys_seconds` | `std::optional<T>` |
| `sum(field)` | Integer | `std::optional<std::int64_t>` |
| `sum(field)` | `float` or `double` | `std::optional<double>` |
| `avg(field)` | Integer, `float` or `double` | `std::optional<double>` |

Numeric fields include the [supported integer types](CODECS.md), `float`
and `double`. Booleans, blobs and custom types support counting only.
Extrema, sums and averages skip NULLs and return one empty optional when
there are no non-NULL inputs. This also applies to required fields on
empty inputs. A sum of zero is a present value.

## Query rules

- Select statically identified fields, including [qualified sources](SOURCES.md).
  The compiler checks the source, operation, input type and output mapping.
  Different aggregates on one field are allowed. Repeating an identical
  expression or nesting aggregates fails at compile time. To mix a bare
  field and an aggregate, use [typed grouping](GROUPING.md) and include
  the field in the keys.
- Use [dynamic filters](DYNAMIC.md) and variable-length lists as usual.
  Runtime values remain bound in predicate order. Aggregate expressions
  consume no parameter slots. The aggregate operand stays typed so the
  result type is known before execution.
- On a [left join](JOINS.md), `count()` includes the unmatched row.
  Count a required key from the right source to count matching children.
  One parent with three children contributes three joined rows.
- A source-field ordering is invalid for this summary. Static ordering
  fails compilation. Dynamic ordering returns an error before dispatch.
  Limit and offset apply to the single output row. A zero limit or a
  positive offset suppresses it.
- Both [eager](PROJECTIONS.md) and [streaming](STREAMING.md) reads retain
  their usual result containers and checked positional decoding. For a
  streamed scalar sum, an empty outer optional means end of results and
  an empty inner optional means the row contains SQL NULL.

## SQLite semantics

SQLite uses its [native aggregates](https://www.sqlite.org/lang_aggfunc.html).
Counts inspect row or value presence. For extrema, sums and averages,
the driver checks each non-NULL operand before SQLite can coerce a
malformed stored value. The check runs inside the same statement using
an aggregate FILTER and a connection-local function. A mismatch fails
the statement. The column remains the aggregate argument, preserving its
collation for text extrema. This adds work per input and can prevent
SQLite's single-index-lookup optimization for MIN or MAX.

Integer totals use signed 64-bit arithmetic. SQLite reports integer
overflow as an error. Real totals and averages use approximate floating
point arithmetic, including averages of large integers. The result codec
rejects non-finite numbers. Streaming errors surface when stepping the
cursor. No aggregate opens a transaction or issues a second query.

See the [SQLite comparisons](../tests/query/aggregates.cpp),
[negative compilation cases](../tests/query/invalid.cpp) and
[backend contract](BACKENDS.md#aggregate-projections).
