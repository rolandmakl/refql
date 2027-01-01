# Annotation-driven SQLite schemas (M4 and M4.1)

Link `refql::sqlite_mapping` and include `<refql/sqlite/schema.hpp>`. This
example previews the SQL and then creates a table and an index inside a
caller-owned transaction.

```cpp
#include <refql/sqlite/schema.hpp>

#include <cstdint>
#include <iostream>
#include <optional>
#include <string>

struct [[=refql::table{"users"}]] user
{
    [[=refql::primary_key{}]] std::int64_t id;
    [[=refql::unique{}]] std::string username;
    [[=refql::column{"display_name"}, =refql::indexed{}]] std::string name;
    std::optional<int> age;
    [[=refql::transient{}]] std::string cache;
};

refql::result<void> install(refql::sqlite::connection& db)
{
    auto tx = db.begin_transaction();
    if (!tx)
        return refql::unexpected(tx.error());
    auto created = refql::sqlite::create_table<user>(db);
    if (!created)
        return created;
    return tx->commit();
}

int main()
{
    for (const auto& sql : refql::sqlite::schema_sql<user>())
        std::cout << sql << '\n';

    auto db = refql::sqlite::connection::open(":memory:");
    if (!db)
        return 1;
    auto installed = install(*db);
    if (!installed)
        std::cerr << installed.error().message << '\n';
    return installed ? 0 : 1;
}
```

The two statements are returned separately, in execution order.

```sql
CREATE TABLE "users" ("id" INT NOT NULL PRIMARY KEY, "username" TEXT NOT NULL UNIQUE, "display_name" TEXT NOT NULL, "age" INTEGER)
CREATE INDEX "refql_5_users_display_name" ON "users" ("display_name")
```

## Annotation rules

| Annotation | Meaning |
|---|---|
| `table{"users"}` | Override the unqualified C++ type name. Anonymous types need an explicit table name for DDL. |
| [`sql_view{"summary"}`](RELATIONS.md#sql-views) | Map an ordinary view for read queries. |
| `references{^^user::id}` | Declare a logical join without a database constraint. |
| `column{"display_name"}` | Override the member name for DDL and result matching. |
| `primary_key{}` | One optional key declaration per table. Its value must be supplied and non-NULL. |
| `primary_key{.generated = true}` | M5 opt-in for a generated `std::int64_t` key. |
| `default_value{1}` | Supply a literal when an INSERT omits the column. |
| `default_expression{refql::current_timestamp}` | Use the database clock. |
| `generated_column{formula}` | Compute a read-only column in the database. |
| `unique{}` | Add a single-column UNIQUE constraint. SQLite permits multiple NULLs. |
| `composite_primary_key{"team", "user"}` | Define the supplied, non-null [primary key group](COMPOSITE_KEYS.md). |
| `composite_unique{"team", "alias"}` | Require uniqueness of the complete pair. |
| `composite_foreign_key{...}` | Link local persisted names to a complete declared key. |
| `composite_references{...}` | Declare a logical relationship for joins, including views. |
| `indexed{}` | Generate a separate non-unique index on this column. |
| `composite_index{"team", "id"}` | Declare an ordered, non-unique multi-column index on the record type. |
| `foreign_key{^^user::id}` | Reference a persisted primary or unique member. |
| `not_null{}` | Assert the default for a non-optional value. A conflict with `std::optional` is an error. |
| `transient{}` | Skip the member for DDL, codec checks, binding and decoding. Its default initializer runs when reading a record. |

See [defaults and generated columns](DEFAULTS.md) for formulas, supported
literal and clock types, partial writes and backend-specific storage.

Use the `refql::` prefix as in the example. All persisted non-optional fields
are NOT NULL. Optional fields are nullable. Columns use the [codec](CODECS.md)
storage class, with one intentional SQLite spelling choice. Caller-supplied integer primary
keys use `INT NOT NULL PRIMARY KEY` because [SQLite gives the exact type
INTEGER special rowid behavior](https://www.sqlite.org/lang_createtable.html#rowid).
[Generated keys](CRUD.md) use `INTEGER NOT NULL PRIMARY KEY` without
AUTOINCREMENT. SQLite's usual column affinity rules still apply. The schema
does not enforce every codec invariant, such as a boolean's allowed numeric
values.

Names are nonempty literal identifiers without embedded NULs. Embedded double
quotes are doubled. A dot is part of the name. SQLite column names must be
distinct under ASCII case folding. Result matching still uses the **exact**
persisted spelling. Generated single-column index names use `refql_<table byte length>_<table>_<column>`.
The length distinguishes pairs that would otherwise collide on underscores.

Duplicate declarations of the same index, repeated single-use annotations, misplaced table or field annotations, multiple primary keys,
optional keys, redundant indexes on keys or unique columns, and conflicting
transient attributes fail at compile time. A record must have at least one
persisted field. All [M3 structural requirements](MAPPING.md) still apply.

## Composite indexes

```cpp
struct [[=refql::composite_index{"team", "id"},
         =refql::composite_index{"team", "display name", "id"}]] player
{
    [[=refql::primary_key{}]] int id;
    int team;
    [[=refql::column{"display name"}]] std::string name;
};
```

Specify **persisted names** in index order. At the point of the type
annotation the members are still undeclared. During constant evaluation
refql resolves each name to its persisted member position and rejects
unknown or transient fields, repeated columns, duplicate lists and lists
shorter than two columns. A primary key can participate as a tie breaker.
PostgreSQL's supported build accepts up to 32 columns in an index.

Plain names retain the database's native ascending order. For mixed
directions or portable NULL placement, specify directions explicitly.

```cpp
struct [[=refql::composite_index{refql::desc("score"), refql::asc("id")}]] player
{
    [[=refql::primary_key{}]] int id;
    std::optional<int> score;
};
```

SQLite creates `("score" DESC, "id" ASC)`. PostgreSQL creates
`("score" DESC NULLS LAST, "id" ASC)`. On nullable fields, explicit
`asc` puts NULLs first and `desc` puts them last, matching refql queries.
On PostgreSQL a plain nullable name keeps the original `ASC NULLS LAST`.
For a required field, a plain name and explicit `asc` are equivalent.

Both backends create non-unique indexes. SQLite uses
`refql_multi_<table byte length>_<table>_<ordinal>` and PostgreSQL assigns
its own names. Validation checks column positions and directions and
ignores physical names. A composite index does not satisfy an `indexed{}` declaration
on its first column. Both declarations create separate indexes and each
adds work on writes. Create only those the workload needs.

For [keyset pagination](KEYSET.md), include the final primary key in the
index. An index on `(team, id)` supports pages ordered by team then ID.
Validate the schema of existing tables and apply any DDL explicitly.

## CHECK constraints and named indexes

Use [`schema_of`](CONSTRAINTS.md) after the complete entity for row-local
checks and named indexes, including expressions, partial predicates and
unique combinations. These explicit names participate in validation.

## Foreign keys

With the `user` above, this field points to the renamed table `users`.

```cpp
struct note
{
    [[=refql::primary_key{}]] std::int64_t id;
    [[=refql::foreign_key{.target = ^^user::id,
                           .on_delete = refql::referential_action::set_null,
                           .on_update = refql::referential_action::cascade},
      =refql::indexed{}]]
    std::optional<std::int64_t> author;
};
```

`^^user::id` gives the compiler a reflection of the member. It can check the
owning record, column annotations and type together. A string name would
require separate lookup and type information. Renaming a target with `table`
or `column` changes the emitted reference automatically. The C++ types must
match after removing one optional wrapper. A transient member cannot be a
target. A self-reference may name an earlier member of the same record.

The generated clause is `REFERENCES "users" ("id") ON DELETE SET NULL ON UPDATE CASCADE`.
Both actions default to `referential_action::none` (NO ACTION). Other choices are `restrict`, `cascade`,
`set_null` and `set_default`. SET NULL requires an optional source. SET DEFAULT
also accepts a required source with an explicit database default. Use `indexed` explicitly to index a child key.

Create each table explicitly. Opening a connection enables enforcement even
for hand-written SQL. The annotation does not load related objects or issue
joins. See the [relationship tests](../tests/schema/foreign_key.cpp) and
[existing table checks](VALIDATION.md).

## Execution and lifetimes

`refql::record_descriptor<T>` and `visit_fields` continue to expose every
supported C++ field. `refql::entity_descriptor<T>` and `visit_columns` expose
the persisted subset in declaration order. The latter is what the mapper uses.
For the example above, bind four anonymous placeholders. Select `display_name`,
not the C++ name `name`, or supply an equivalent SQL alias.

The compiler filters and validates member metadata and selects physical SQL
types. `schema_sql<T>()` formats owning strings at runtime with no database
access. `create_table<T>(db)` executes them in order and returns the first
error. It never starts a transaction, migrates, drops or replaces a table.
An existing table is an error. Without an explicit transaction, an index
failure can leave earlier statements committed. Use the transaction pattern
above when creation must succeed or fail as a unit.

See the [SQLite introspection and mapping tests](../tests/schema/schema.cpp)
and [compile-failure cases](../tests/schema/invalid.cpp).
