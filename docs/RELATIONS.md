# Savepoints, SQL views and schema inspection

## Savepoints

The C++20 drivers expose the same move-only savepoint contract. Start an
explicit transaction first. The example uses an existing transaction and
accepts one operation only on success.

```cpp
refql::result<void> apply(auto& tx, auto operation)
{
    auto point = tx.make_savepoint();
    if (!point)
        return refql::unexpected(point.error());
    auto status = operation();
    if (!status)
        return status;
    return point->commit();
}
```

- `rollback()` rewinds to the mark and invalidates newer marks. It keeps
  the mark active for another attempt. Use explicit rollback to check for
  errors before continuing after a failed statement.
- `commit()` releases the innermost mark. The outer transaction can still
  roll back all changes. Committing a parent with outstanding children fails.
- An unfinished guard attempts rollback and release on destruction,
  including an early return through `refql::result`. If a stream or bulk
  operation reserves the session, cleanup waits until it finishes. A failed
  cleanup leaves the outer commit blocked. Roll back the transaction.
- Moving transfers ownership. `active()` becomes false on the moved-from
  object, after release, and when the transaction ends. The guard does
  not extend the lifetime of the transaction. SQLite can end the whole
  transaction on a statement error. PostgreSQL can recover from a failed
  statement by rolling back to a mark established before it.
- Serialize access. Reserve the `refql_sp_` prefix for the library and
  avoid changing the managed transaction stack through raw SQL.

See the [shared bulk recovery test](../tests/shared/bulk.hpp) and
[PostgreSQL stream cleanup test](../tests/postgres/streaming.cpp).

## SQL views

Include `<refql/query.hpp>` and the selected backend header. Link the
backend's mapping target. The following record maps an ordinary view,
including one already created by application SQL.

```cpp
struct department
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

struct [[=refql::table{"employees"}]] employee
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^department::id}]] int department_id;
};

struct [[=refql::sql_view{"employee_summary"}]] summary
{
    [[=refql::references{^^department::id}]] int department_id;
    [[=refql::column{"employee_count"}]] std::int64_t count;
};

auto definition()
{
    constexpr auto key = refql::field<^^employee::department_id>;
    return refql::select<employee>().group_by(key).project<summary>(
        refql::into<^^summary::department_id>(key),
        refql::into<^^summary::count>(refql::count()));
}
```

Call `refql::create_view(db, definition())` explicitly when setting up the
database. The application decides when to create or migrate a view.
The source query defines how rows are computed. Its named projection
provides the destination type, and the backend quotes the mapped output
names in projection order. Use `.project<Output>()` for direct matching
by persisted names and types. Use `into` for reordered or computed columns.

Definitions must be parameter-free. Bound predicates and paging are
rejected before DDL. SQLite also rejects definitions that would embed
the direct-only aggregate input checker used for `min`, `max`, `sum` and
`avg`. Both engines accept grouping, `count()` and `count(field)`.
Ordinary reads retain full parameter binding and aggregate support.

```cpp
auto departments_over(auto& db, std::int64_t minimum)
{
    auto query = refql::select<summary>()
        .inner_join(refql::source<department>, refql::field<^^summary::department_id>)
        .where(refql::field<^^summary::count> > minimum)
        .project(refql::field<^^department::name>, refql::field<^^summary::count>);
    return refql::execute(db, query);
}
```

`references` declares a typed join endpoint on a table or view. It creates
no constraint and implies no uniqueness or referential integrity. The
member types must agree after removing optional wrappers. Use `foreign_key`
on tables when the database should enforce the relationship.

SQL views are read-only through their mapped types. Use the existing
typed and dynamic SELECT builders, projections, prepared queries, streams
and [borrowed result callbacks](BORROWED_VIEWS.md). Table creation,
mutations and physical key or index declarations are rejected at compile
time. These checks do not restrict raw SQL.

## Names and introspection

`sql_name_of` returns an unquoted `std::string_view` with static storage
at compile time. It resolves table, view and column overrides. It accepts
a reflected type, variable or member, a record object by reference, or a
typed field token. For a runtime field value, use its member reflection
to retain the declaring type and member identity.

```cpp
static_assert(refql::sql_name_of<employee>() == "employees");
static_assert(refql::sql_name_of(^^summary) == "employee_summary");
static_assert(refql::sql_name_of(^^summary::count) == "employee_count");
static_assert(refql::sql_name_of(refql::field<^^summary::count>) == "employee_count");
```

Include `<refql/schema.hpp>` and the selected backend header. Metadata
queries bind runtime names and return owning results through `refql::result`.
Each operation that takes a name also accepts a record type.

| Runtime call | Typed equivalent | Success value |
|---|---|---|
| `list_tables(db)` | — | Table names |
| `list_views(db)` | — | Ordinary view names |
| `table_exists(db, name)` | `table_exists<T>(db)` | Boolean |
| `view_exists(db, name)` | `view_exists<T>(db)` | Boolean |
| `inspect_columns(db, name)` | `inspect_columns<T>(db)` | Ordered `inspected_column` records with one-based positions |
| `inspect_primary_key(db, name)` | `inspect_primary_key<T>(db)` | Column names in key order |
| `inspect_checks(db, name)` | `inspect_checks<T>(db)` | Names, parsed CHECK predicates and validation status |
| `inspect_indexes(db, name)` | `inspect_indexes<T>(db)` | Physical indexes with ordered key terms, including [parsed expressions and partial predicates](CONSTRAINTS.md#inspect-and-validate) |
| `inspect_foreign_keys(db, name)` | `inspect_foreign_keys<T>(db)` | References with paired columns in constraint order |

The scope is SQLite `main` or the PostgreSQL connection schema (default
`public`). PostgreSQL view inspection includes materialized views.
Missing objects yield
false from existence checks and an error from inspection. A present
object can have an empty key, index or foreign key list. Default expressions
and declared types retain native spellings. Unavailable properties remain
empty optionals. A SQLite rowid alias can generate keys without a physical
primary key index.

`validate_view<T>(db)` checks the object kind, exposed column names and
available type information. SQLite compares affinities and PostgreSQL
compares binary type identifiers. Compatible mode tolerates extra columns.
A valid report means no known mismatches. Computed SQLite columns may
have no declared type, and view nullability is generally unknown. Decoding
still checks every value. Validation makes no claim about the SQL defining
a view. `validate_schema<Ts...>` accepts mixed tables and views in order.
Use an explicit transaction with suitable isolation for a consistent
snapshot across multiple catalog reads.

See the [shared database tests](../tests/shared/relations.hpp).
