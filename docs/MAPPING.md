# Reflected SQLite records (M3)

Link `refql::sqlite_mapping` to opt into GCC 16.2's C++26 reflection support.
This target also links the C++23 [SQLite driver](SQLITE.md). The example
uses hand-written SQL. See [M4 schemas](SCHEMA.md) for generated DDL. CRUD generation is a later milestone.

```cmake
add_subdirectory(refql)
add_executable(example main.cpp)
target_link_libraries(example PRIVATE refql::sqlite_mapping)
```

```cpp
#include <refql/sqlite.hpp>
#include <refql/sqlite/mapping.hpp>

#include <iostream>
#include <optional>
#include <string>

struct person
{
    int id;
    std::string name;
    std::optional<int> age;
};

refql::result<person> round_trip(const person& input)
{
    using namespace refql::sqlite;
    auto db = connection::open(":memory:");
    if (!db)
        return std::unexpected(db.error());

    auto created = db->execute("CREATE TABLE people(id INTEGER, full_name TEXT, age INTEGER)");
    if (!created)
        return std::unexpected(created.error());

    auto insert = db->prepare("INSERT INTO people(id, full_name, age) VALUES (?, ?, ?)");
    if (!insert)
        return std::unexpected(insert.error());
    auto inserted = bind_record(*insert, input).and_then([&] { return insert->execute(); });
    if (!inserted)
        return std::unexpected(inserted.error());

    auto query = db->prepare("SELECT age, full_name AS name, id FROM people");
    if (!query)
        return std::unexpected(query.error());
    auto row = query->step();
    if (!row)
        return std::unexpected(row.error());
    // This example just inserted the only row. In a lookup, check row->has_value().
    return read_record<person>(row->value());
}

int main()
{
    auto result = round_trip({17, "Ada", std::nullopt});
    if (!result) {
        std::cerr << result.error().message << '\n';
        return 1;
    }
    std::cout << result->name << '\n';
}
```

## Mapping contract

- `bind_record(stmt, object)` requires one anonymous `?` per persisted field in C++
  declaration order. It checks the full parameter layout before writing.
  Named and numbered slots are rejected. SQLite cannot tell us whether the
  SQL author put individual placeholders in the intended order. Use explicit
  column lists. For other layouts, use [bind_value](CODECS.md).
- Binding never executes or resets a statement. Call `reset()` before reuse.
  A shape error leaves existing bindings untouched. A field failure on a ready
  statement clears its bindings to avoid mixing old and new values. Check the
  result and rebind successfully before executing.
- `read_record<T>(row)` requires exactly one column per persisted field, matched by
  case-sensitive SQL name. Reordering works. Missing, duplicate, extra and
  unknown names fail before any values are read. Use `AS` for renamed columns
  or expressions. Even optional members require a column. Only SQL NULL
  represents an absent value.
- Standalone `read_record` validates the current row on every call. SQLite
  and PostgreSQL lists, full-record and named SELECTs and inspection loops
  resolve a fixed-size index array on their first row and reuse it for that
  execution only. Names in declaration order match directly. A reordered
  column falls back to a name search. Empty results skip resolution.
  Each value still goes through its codec on every row.
- Reads default-construct a record and move-assign its fields. Each field uses
  its [codec](CODECS.md), including custom specializations. On failure the
  partial record is discarded. Field errors retain their native codes and
  operation, and prefix the message with the member name. Decoded values own
  their storage and outlive the row and connection.

## Reflection without SQLite

Link `refql::reflection` and include `<refql/reflection/record.hpp>` for just
the visitor and descriptor. `refql::record_descriptor<T>::members` stores the
reflected member sequence for constant evaluation. `names` is a compile-time
array of string views usable at runtime. Static members are ignored.

```cpp
refql::visit_fields(object, [](std::string_view name, auto& field) {
    std::cout << name << " (" << sizeof(field) << " bytes)\n";
});
```

GCC expands `template for` at compile time. Each member splice produces a
typed access like `object.name` on the actual object. This replaces a manually
maintained tuple of member pointers. The callback runs once per field in
declaration order and can mutate writable fields on a mutable record.

`refql::reflected_record<T>` requires a complete class with no bases and one
or more public named non-static fields. Unions, hidden fields and bit-fields
are rejected. `refql::sqlite::mappable_record<T>` additionally requires a
default-initializable, move-constructible record and move-assignable fields
with codecs for persisted members. As of M4, `visit_fields` still walks all
fields. Binding and decoding use `visit_columns`, which honors `refql::column`
overrides and skips `refql::transient` members.

See [reflection tests](../tests/mapping/reflection.cpp) and
[SQLite mapping tests](../tests/mapping/record.cpp).
