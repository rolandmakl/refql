# Defaults and generated columns

A database default supplies a value when an INSERT omits a column. A
generated column derives its value from the row on every write. Both
are visible to clients that use ordinary SQL. A C++ member initializer
affects only objects constructed in C++.

## Declare a table

Include `<refql/query.hpp>` and either `<refql/sqlite.hpp>` or
`<refql/postgres.hpp>`. Link the corresponding mapping target.

```cpp
struct order_line
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::unique{}]] std::string product;
    [[=refql::column{"unit price"}]] int price;
    [[=refql::default_value{1}]] int quantity;
    [[=refql::generated_column{
        refql::field<^^order_line::quantity> * refql::field<^^order_line::price>
    }]] int total;
    [[=refql::default_value{"pending"}]] std::optional<std::string> status;
    [[=refql::default_expression{refql::current_timestamp}]] std::chrono::sys_seconds created;
};

constexpr auto id = refql::field<^^order_line::id>;
constexpr auto product = refql::field<^^order_line::product>;
constexpr auto price = refql::field<^^order_line::price>;
constexpr auto quantity = refql::field<^^order_line::quantity>;
constexpr auto total = refql::field<^^order_line::total>;
constexpr auto status = refql::field<^^order_line::status>;
constexpr auto created = refql::field<^^order_line::created>;
```

Call `refql::create_table<order_line>(db)` explicitly. The expression uses
earlier members of the same record. Reflection resolves their persisted
names once the enclosing class is complete. A formula must be a constant
field expression representable by the [schema AST](AST.md), with the
destination's value type. Nullable inputs require a nullable destination
when the expression can propagate NULL. Generated dependencies, other
tables, transient members, subqueries, parameters and volatile functions
are outside this subset. Primary keys have their own policy. A column
can have at most one default, identity or generation policy.

`generated_column{formula}` uses `generation_storage::stored`. SQLite also
accepts `generated_column{formula, refql::generation_storage::virtual_}`.
PostgreSQL 17 rejects virtual generation before executing DDL.
`create_table` returns an error on unsupported rendering. The existing
`schema_sql<T>()` preview returns a vector and throws `std::invalid_argument`
if the backend cannot render the definition.

The database evaluates the formula with its native arithmetic, NULL and
overflow rules. No refql SQLite functions are required to reopen the
table from another application. Use ranges that fit the database and
the mapped type. A decoding error can still occur after a successful
write. Use an explicit transaction when a failed decode must roll back.

### Literal and clock defaults

`default_value` accepts a string literal, boolean, in-range integer or
finite floating-point constant of the mapped type. Text is quoted as a
literal. A string such as `"CURRENT_TIMESTAMP"` stays text. Embedded NUL
bytes and session-dependent PostgreSQL escape spellings are rejected.
Integral and text defaults and integer formulas use static trees.
Floating-point formatting uses a shared, immutable tree initialized on
first use because floating-point `to_chars` is unavailable during constant
evaluation on the pinned toolchain.

`default_expression` accepts `current_date`, `current_time` or
`current_timestamp` on strings, with the engine's own text representation
and time zone rules. For a portable instant use `current_timestamp` on
`std::chrono::sys_seconds`. SQLite supplies epoch seconds with `unixepoch()`.
PostgreSQL truncates its transaction timestamp to whole seconds. A long
transaction can therefore assign the same time to several writes.

## Choose what to supply

```cpp
auto command = refql::insert<order_line>()
    .set(product, "Keyboard")
    .set(price, 120)
    .returning(id, quantity, total, status, created);
auto rows = refql::execute(db, command);
```

The database supplies quantity 1, total 120 and status `"pending"`.
Adding `.set(status, std::nullopt)` writes SQL NULL. Adding
`.set(quantity, 0)` writes zero and produces total zero. A missing nullable
column with no default becomes NULL. If all fields can be omitted,
`refql::execute(db, refql::insert<T>())` uses `DEFAULT VALUES`.

Typed `set` rejects duplicates, incompatible types and writes to generated
or identity columns. The typed command becomes executable when all
required columns have values. Each step owns its operands. To choose
fields at runtime use the same persisted names as the dynamic SELECT API.

```cpp
auto add_line(auto& db, std::string_view item, int cost) -> refql::result<std::int64_t>
{
    auto command = refql::dynamic_insert<order_line>();
    command.set(product, item);
    if (auto added = command.set("unit price", cost); !added)
        return refql::unexpected(std::move(added.error()));
    return refql::execute(db, command);
}
```

The count is the number of affected rows. Use `.returning(id)` for keys.
`command.resolve(name)` also returns a checked field accepted by `set`.
Runtime errors stay with the command. An invalid or incomplete command
fails before preparation. Bind order follows `set` order. A prepared
command accepts new values of the same shape. Changing the ordered
targets, projection or conflict action requires another plan.
`prepare_insert`, eager PMR results and async execution use the existing
[write interfaces](RELATIONAL_QUERIES.md) and resource lifetime rules.

## Existing records, updates and batches

```cpp
order_line input{.product = "Mouse", .price = 50};
auto add = refql::insert(input).omit(quantity, status, created);
auto result = refql::execute(db, add.returning(id, total));

auto merge = refql::upsert(input, product).omit(quantity, status, created);
auto saved = refql::execute(db, merge.returning(quantity, total));
```

`insert(db, input)` continues to return a key. Full-record writes bind
every writable field, including zero, false, empty strings and disengaged
optionals. The object stays unchanged. Use `omit` on a command to skip a
defaulted or nullable field. The lvalue overloads taking a name or
resolved field return `result<void>` and mutate the command. A conflict
key must be supplied. The standard upsert action leaves omitted fields
unchanged on conflict. Custom conflict assignments remain explicit.

Full updates write all writable non-key members. To retain an existing
creation time use `update<order_line>().set(price, 55).where(id == key)`.
Queries, projections and RETURNING can read a generated value. Neither
typed nor dynamic assignments can write it. `insert_select` and
`dynamic_insert_select` accept explicit target lists that omit defaulted
and nullable fields. Full-record bulk operations, SQLite rowid keys,
PostgreSQL pipelines and binary COPY skip generated columns automatically.
A batch of full records uses one consistent shape. For repeated partial
inserts with one shape, reuse `prepare_insert`.

## Inspect and validate

Include the backend's `parser.hpp` to use `inspect_expressions<T>(db)`.
Each generated expression carries its storage mode. For an explicit
comparison call `validate_table<T>(db)`. Ordinary CRUD performs no schema
inspection. The validator parses definitions, resolves column names and
compares trees. Whitespace, redundant parentheses and supported catalog
spellings can differ. Algebraic equivalence is outside the comparison.

| Issue | Meaning |
|---|---|
| `missing_default`, `unexpected_default` | Only one side declares a default. |
| `default_mismatch` | The two supported defaults differ. |
| `generation_mismatch` | A generation policy or its formula differs. |
| `generation_storage_mismatch` | Stored and virtual generation differ in exact mode. |
| `expression_indeterminate` | Parsing or resolution could not establish equivalence. |
| `unsupported_definition` | The target backend cannot represent the requested definition. |

Compatible mode allows an additional database default on an ordinary
mapped column and tolerates a storage difference for equivalent formulas.
Omitting a nullable field then uses the actual database default. Both
modes require declared defaults and generation formulas to match.
An indeterminate comparison always produces an issue. Validation does
not migrate an existing table.

See the [shared integration tests](../tests/query/defaults.cpp) and
[paired SQL benchmark](benchmarks/m29.md).
