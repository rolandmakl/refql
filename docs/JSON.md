# JSON and JSONB

Use a document for attributes whose names or structure vary between rows.
Keep keys, relationships and frequently filtered values in ordinary columns
when their shape is stable. For a hot path inside a document, a generated
column or expression index can avoid extracting the value on every scan.

## Storage

```cpp
struct product {
    [[=refql::primary_key{}]] int id;
    refql::jsonb data;
    std::optional<refql::json> original;
};

constexpr auto data = refql::field<^^product::data>;
constexpr auto memory = refql::json_path{"hardware", "memory"};

auto saved = refql::insert(db, product{
    1, refql::jsonb{R"({"hardware":{"memory":32},"tags":["new"],"price":null})"},
    std::nullopt
});
```

| C++ type | SQLite | PostgreSQL |
|---|---|---|
| `refql::json` | TEXT with a validity check | JSON |
| `refql::jsonb` | SQLite JSONB BLOB with a strict validity check | JSONB |
| `std::optional<...>` | Also allows SQL NULL | Also allows SQL NULL |

Both owners expose UTF-8 through `.text()`, a string view into the
document. Construction copies or moves the text. A default document
contains `null`. Construction does no parsing or database I/O. Mapped
writes validate through the engine, so always check the returned result.
Preserve the original text with `json`. A binary round trip or mutation
can change whitespace, key order, duplicate keys and number spelling.
C++ equality compares the returned bytes. For a portable SQL predicate,
compare extracted scalars.

SQLite JSONB needs SQLite 3.45 or newer with JSON support. Creating a
mapped document table checks the available functions. An unavailable
feature returns an error. Check `refql::sqlite::features(db)` when
deploying to a reduced build. Explicit schema validation checks the
SQLite constraints as well as storage types. Existing plain TEXT or BLOB
columns lack these constraints. Migrations remain application-owned.

The SQLite and PostgreSQL binary representations are engine-specific.
The SQLite renderer uses `jsonb(?1)` on input and `json(column)` on
output for binary documents. Use those conversions yourself with raw SQL.
The SQLite document codec expects text at this boundary. Raw SQL is
responsible for validating its own projections and enforcing constraints.
The PostgreSQL codec checks the JSONB wire version and uses native
parameter and result types. Existing [PostgreSQL wrappers](POSTGRES_NATIVE.md)
and [SQLite JSON helpers](SQLITE_NATIVE.md) remain available.

## Reads and paths

```cpp
auto ram = refql::json_value<int>(data, memory);
auto q = refql::select<product>().where(ram >= 16).project(
    ram,
    refql::json_value<std::string>(data, {"tags", 0}),
    refql::json_at(data, {"hardware"}),
    refql::json_type(data, {"price"})
);
auto rows = refql::execute(db, q);
```

`json_path` owns its segments. A string is one object member, including
dots, brackets and apostrophes. The string `"0"` denotes a member and the
integer `0` denotes the first array element. An empty path selects the
document. A path accepts up to 64 segments and nonnegative indexes through
`INT_MAX`. For portability, double quotes, backslashes and control characters
in member names are rejected. Use `.valid()` to check user input before
execution. An invalid path cannot execute as a root lookup.

```cpp
refql::json_path path{"hardware"};
path.push_back(runtime_key);
if (!path.valid()) return invalid_input();

auto q = refql::dynamic_select<product>();
auto doc = q.resolve_as<refql::jsonb>("data").value();
q.where(refql::json_exists(doc, path));
auto result = refql::execute(db, q.project(refql::json_value<int>(doc, path)));
```

All free functions work on resolved fields. For a nullable column, resolve
its exact projected type, such as `std::optional<refql::json>`. When the
document representation is also selected at runtime, use
`q.resolve(name).value().json_value<int>(path)`. To choose the result
domain at runtime, use `field.json_value(path, refql::aggregate_input::i32)`
and recover the expression with `.value().as<int>()`. Each resolution and
recovery returns a checked result. Handle errors before using `.value()`.

Path segments are bound in order after the document and before any
replacement. Reuse prepared queries with different keys or indexes of the
same shape. Changing the number of segments or changing a key to an index
requires a new statement.

| Operation | Missing | JSON null | SQL NULL document |
|---|---|---|---|
| `json_value<T>` | empty optional | empty optional | empty optional |
| `json_at` | empty optional | engaged `json{"null"}` | empty optional |
| `json_type` | `json_kind::missing` | `json_kind::null` | empty optional |
| `json_exists` | false | true | empty optional |
| `json_is_null` | false | true | empty optional |
| `json_array_length` | empty optional | empty optional | empty optional |

`json_type` also returns `boolean`, `number`, `string`, `array` or
`object`. The latter four inspection operations propagate document
nullability. Array length returns an optional 64-bit integer and rejects
non-arrays. Scalar extraction supports strings, bool, the existing
integer domains, float and double. A wrong kind or out-of-range value
fails the query. A string containing digits stays a string. Engines can
normalize exponent notation and large numbers differently. Use integer
tokens for integer extraction and mapped [decimal columns](DECIMALS.md)
for exact money. Use well-formed UTF-8 and unique object keys for
portable data. PostgreSQL JSONB also rejects escaped U+0000.

Runtime paths can validate a scalar with one lookup. SQLite uses
`json_type` for booleans, `->` for integers from 3.38 and `jsonb_extract`
for strings from 3.45. Older versions retain the corresponding kind and
value checks. PostgreSQL uses the extracted token for booleans and for
integers in nonempty JSON paths. JSONB integers still require a separate
kind check to avoid rounding fractional values. For PostgreSQL errors,
use SQLSTATE rather than matching message text. See the
[runtime path benchmarks](benchmarks/m33.md#s7-and-p10).

## Changes

```cpp
auto increment = refql::coalesce(refql::json_value<int>(data, memory), 0) + 1;
auto changed = refql::json_set(data, memory, increment);
auto write = refql::update<product>()
    .set(data, refql::json_append(changed, {"tags"}, "upgraded"))
    .where(refql::field<^^product::id> == 1)
    .returning(refql::json_value<int>(data, memory));
auto values = refql::execute(db, write);
```

The functions produce expressions of the input document type. Use them
in projections, dynamic updates and conflict assignments as well. Text
becomes a JSON string. Pass an owning document to embed a JSON subtree.
Use `refql::json_null` for JSON null. An SQL NULL document or SQL NULL
replacement propagates SQL NULL. PostgreSQL edits use JSONB internally,
including edits of JSON columns. Use `to_json` or `to_jsonb` to change the
result representation explicitly.

| Function | Effect |
|---|---|
| `json_set` | Create or replace an object member, or replace an existing element |
| `json_insert` | Add an absent object member, preserving an existing member |
| `json_replace` | Replace only an existing member or element |
| `json_remove` | Remove a member or element |
| `json_append` | Append one value to the selected array, including a root array |
| `json_array_insert` | Insert before an index and shift later elements. An index equal to the length appends |

Missing parents and out-of-range positions leave the document unchanged.
A present parent of the wrong kind is an error. Only append accepts an
empty mutation path. SQLite rebuilds the affected array for insertion
with shifting. Prefer append when insertion order permits it.

## Fixed paths and allocation

Use a captureless lambda to freeze a schema expression. The renderer
quotes each constant and emits the same deterministic SQL for DDL and
queries. A runtime path parameter cannot reliably match a fixed-path
expression index.

```cpp
constexpr auto ram_key = refql::schema_expr<[] {
    return refql::json_value<int>(data, memory);
}>;
consteval auto schema_of(std::type_identity<product>) {
    return refql::schema{refql::index{"product_ram", ram_key}};
}
auto indexed = refql::select<product>().where(ram_key == 32);
```

The schema subset uses a direct document field and a nonempty static
path. It supports extraction of `int`, `std::int64_t`, `bool` and
`std::string`, plus existence, JSON null and kind tests. See
[the integration test](../tests/query/json.cpp) for CHECK, generated
column and index examples.

[PMR execution](PMR.md) materializes `refql::pmr::json` and
`refql::pmr::jsonb` using the caller's resource. Keep it alive until all
results have been destroyed. Borrowed callbacks receive `json_view` or
`jsonb_view`. Copy the record with `refql::own` or
`refql::pmr::materialize` during the callback to retain it. The view
avoids an owning C++ copy. The engine can still serialize binary storage.

[100,000-row SQL comparison](benchmarks/m33.md)
