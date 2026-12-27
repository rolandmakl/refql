# Schema inspection and maintenance (M9)

The application decides whether to migrate, rebuild a disposable cache or
stop and report a difference. refql provides independent operations for
checking structure, scanning stored relationships and choosing when to
acquire a SQLite write transaction. Opening a database runs none of these
checks and leaves its application version alone.

## Check the tables an operation needs

Include `<refql/schema.hpp>` for the common API. SQLite users can include
`<refql/sqlite.hpp>` and link `refql::sqlite_mapping`.

```cpp
auto report = refql::validate_schema<Book, Author>(db);
if (!report)
    return refql::unexpected(report.error());

for (const auto& table : report->tables)
    for (const auto& issue : table.issues)
        std::cerr << table.table << '.' << issue.column << " expected "
                  << issue.expected << ", found " << issue.actual << '\n';
```

Pass one or more reflected records. The compiler expands the type list
into calls to [validate_table](VALIDATION.md) or [validate_view](RELATIONS.md#sql-views).
At runtime the backend inspects each requested mapping in order, including
any repeated requests. For discovery by name, see
[catalog inspection](RELATIONS.md#names-and-introspection).
The default mode is `refql::validation_mode::exact`. Pass
`refql::validation_mode::compatible` as the second argument to apply
the same relaxed rules to every table.

A successful `result<schema_validation_report>` owns one `schema_report` per
request, including clean tables. `report->valid()` means all reports are
clean. Missing tables and other differences accumulate. An inspection
error stops the sequence and returns the original error without a partial
report. Unlisted tables are outside the check. Include parent tables
explicitly if their definitions matter.

Validation reads metadata and leaves row data untouched. To keep several
inspections consistent under concurrent changes, run them in an explicit
transaction on the same connection.

## Scan foreign keys explicitly

Include `<refql/sqlite/integrity.hpp>` or `<refql/sqlite.hpp>` and link
`refql::sqlite`. The driver can inspect a database without C++ reflection
or any mapped entity definitions.

```cpp
auto report = refql::sqlite::check_foreign_keys(db);
if (!report)
    return refql::unexpected(report.error());

for (const auto& v : report->violations) {
    std::cerr << v.child_table << " references " << v.parent_table
              << " via foreign key " << v.foreign_key_id;
    if (v.rowid)
        std::cerr << " at row " << *v.rowid;
    std::cerr << '\n';
}
```

This runs [SQLite's foreign_key_check](https://www.sqlite.org/pragma.html#pragma_foreign_key_check)
on all of `main`, excluding temporary and attached databases. It can scan
large tables. The owning `foreign_key_report` stores one entry per violation.
Both reports in this guide can outlive the connection.

- `valid()` means the scan found no violations. A failed scan, including a
  malformed foreign-key definition that SQLite cannot check, returns an error.
- `rowid` is an optional signed 64-bit SQLite rowid. It is empty for a
  WITHOUT ROWID child. A rowid can differ from a mapped primary key.
- `foreign_key_id` identifies the entry in the child's
  [foreign_key_list](https://www.sqlite.org/pragma.html#pragma_foreign_key_list).
- The scan sees the connection's pending changes, including violations of
  deferred constraints. It starts no transaction and leaves enforcement
  unchanged. A clean scan says nothing about whether enforcement is enabled.

## Application-owned migration and cache rebuild

The [catalog example](../examples/maintenance/main.cpp) creates an in-memory
version 1 database and calls two independent
[application functions](../examples/maintenance/catalog.hpp).

1. `upgrade_v1_to_v2` starts an [immediate transaction](SQLITE.md#transactions)
   and reads [main.user_version](https://www.sqlite.org/pragma.html#pragma_user_version)
   inside it. Only version 1 is accepted. The application adds a nullable
   year, validates the resulting books table, checks stored relationships,
   records version 2 and commits. The C++ member `display_title` retains
   the persisted name `title` through a column annotation.
2. `rebuild_title_cache` deliberately drops only the application's derived
   table. It recreates the table and repopulates it from the durable books
   in a separate transaction. The application calls this function explicitly.
   Drift or a failed upgrade never triggers a rebuild.

Both functions return immediately on error. The active guard attempts
rollback on scope exit. Applications that need to report rollback errors
should call `rollback()` explicitly while the guard is active. The
[file-backed test](../tests/schema/maintenance.cpp) reopens a failed
upgrade, repairs the fixture, retries and verifies durable data and version.
It also checks that a failed cache rebuild restores the old cache.

Run the example through the `schema.maintenance_example` CTest target or
build it inside the development container.

```sh
cmake -S examples/maintenance -B /tmp/catalog -G Ninja
cmake --build /tmp/catalog
/tmp/catalog/maintenance
```
