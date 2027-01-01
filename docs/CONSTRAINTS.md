# CHECK constraints and named indexes

A catalog keeps archived products. A warehouse may reuse an archived SKU,
but two active products must never share the same case-folded SKU in one
warehouse. A partial unique index enforces this rule even when two clients
write concurrently.

## Declare the contract

Include `<refql/sqlite.hpp>` or `<refql/postgres.hpp>` and the common
`<refql/query.hpp>`. Put the customization next to the complete entity,
before its first schema use. ADL finds it through `std::type_identity`.
In a shared header, use `inline constexpr` for reusable expressions.

```cpp
struct product {
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"part number"}]] std::string sku;
    int warehouse;
    std::optional<int> price;
    std::optional<int> deleted;
};

inline constexpr auto sku = refql::field<^^product::sku>;
inline constexpr auto warehouse = refql::field<^^product::warehouse>;
inline constexpr auto price = refql::field<^^product::price>;
inline constexpr auto deleted = refql::field<^^product::deleted>;
inline constexpr auto normalized = refql::schema_expr<[] { return refql::lower(sku); }>;
inline constexpr auto active = refql::schema_expr<[] { return deleted.is_null(); }>;

consteval auto schema_of(std::type_identity<product>)
{
    return refql::schema{
        refql::check{"valid_price", price > 0},
        refql::check{"valid_warehouse", warehouse >= 0},
        refql::index{"live_sku", warehouse.ascending(), normalized.descending()}
            .unique().where(active),
        refql::index{"cheap", price}.where(price < 10),
        refql::index{"adjusted", refql::schema_expr<[] { return price + 1; }>}
    };
}
```

- A CHECK rejects false. SQL unknown passes, so a missing price is allowed.
  Use a required field when the value must be present.
- An index includes only rows where its predicate is true. Omit `.where()`
  to cover all rows. Omit `.unique()` to permit duplicates. Both modifiers
  work in either order. Database NULL semantics apply to unique keys.
- Plain terms use native ascending order. Explicit ascending places NULLs
  first and descending places them last. Names are quoted identifiers.
  Choose index names unique across the schema. PostgreSQL 17 in the
  pinned build accepts 63-byte names and up to 32 key terms.
- Whole-table keys for relationships and UPSERT still come from the
  [key declarations](COMPOSITE_KEYS.md). A partial index cannot establish
  global uniqueness. An expression key identifies the computed value.
- Use ordinary expressions directly in DDL when no reuse is needed.
  For example, `refql::index{"lookup", refql::lower(sku)}` indexes all SKUs.
  Valid expressions are constant-evaluable, row-local trees of persisted
  fields, supported literals, operators and deterministic scalar functions.
  There is no raw SQL, parameter slot, clock, subquery, aggregate or window
  in this interface. Backend resolution checks types and supported operations.

Preview via `refql::sqlite::schema_sql<product>()` or
`refql::postgres::schema_sql<product>()`. Call `refql::create_table<product>(db)`
inside a caller-owned transaction if table and index creation must be atomic.
The library prepares the DDL list before execution. An existing index name or
a database restriction can still fail a later statement. The application
owns migration of existing tables.

## Reuse the expression in a lookup

```cpp
auto lookup(int site, const std::string& value)
{
    return refql::select<product>()
        .where(warehouse == site)
        .where(active && normalized == value);
}

auto dynamic_lookup(int site, const std::string& value, bool archived)
{
    auto q = refql::dynamic_select<product>();
    q.where(warehouse == site).where(normalized == value);
    if (!archived) q.where(active);
    return q;
}
```

Supply the normalized search value. Both `site` and `value` are bound.
Including archived products changes the question and removes the guarantee
that the partial index covers every answer. A full index might then pay for
itself. Check plans using `refql::sqlite::explain_query_plan(db, query)`
or `refql::postgres::explain(db, query)`.

The captureless lambda is a compile-time factory. Its type distinguishes
`price < 10` from `price < 20` even though both ordinary C++ predicate
objects have the same type. Each inline lambda has its own identity.
Reuse a named token when preparing a query and executing it with fresh
values. Only constants **inside** the factory become part of the SQL.
For example, `refql::schema_expr<[] { return price < 10; }>` exposes the
fixed threshold to the planner. `price < limit` binds a changing limit.
A planner may be unable to prove that a bound threshold implies a partial
index predicate.

`schema_expr` explicitly requests the database's native expression
semantics. This matters for arithmetic overflow, division, conversion,
collation and case mapping. SQLite can match `lower(sku)` to an expression
index but a checked wrapper changes that expression. Use ordinary
[checked expressions](RELATIONAL_QUERIES.md#running-computed-queries) when intermediate range checks are
required. Result decoding continues to check the destination type.
The token works in typed and dynamic scalar queries, prepared reads and
[PMR results](PMR.md). Its metadata is static and needs no caller arena.

## Inspect and validate

```cpp
auto checks = refql::inspect_checks<product>(db);
auto indexes = refql::inspect_indexes(db, "product");
auto report = refql::validate_table<product>(db);
```

Each `inspected_check` carries an optional name, a parsed predicate and
a validation flag. Each index term carries a column name or a parsed
expression. A partial index also has a predicate. Parsing can fail for
one expression while the catalog read succeeds. Inspect the nested
`parse_result` before using its tree. SQLite extracts expressions from
tokenized schema text. PostgreSQL supplies deparsed expressions and the
validation status of each constraint.

Both validation modes match these objects by name and compare ordered
terms, direction, PostgreSQL NULL placement, uniqueness, predicates and
CHECK definitions. Existing annotation-only indexes keep their structural
matching rules. The [AST comparator](AST.md#choosing-a-comparison)
preserves operand order and casts in index expressions. PostgreSQL's
catalog spelling of text and negative integer constants is recognized.
Unsupported syntax or unresolved semantics can yield
`expression_indeterminate`. A missing, extra, changed or unvalidated
CHECK fails validation. SQLite's disabled CHECK enforcement also fails
validation. Compatible mode permits extra supported nonunique indexes.
The issue's `column` field identifies a named object for object-level
diagnostics. Validation is explicit and never scans existing rows.

See the [integration tests](../tests/query/constraints.cpp) and
[100,000-row measurements](benchmarks/m30.md).
