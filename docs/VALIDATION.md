# Validating existing SQLite tables (M4.2)

Link `refql::sqlite_mapping` and include `<refql/sqlite/schema.hpp>`. Validation
reads one table in `main`. It never creates or modifies an object, scans data
rows, enables foreign keys or starts a transaction. Use an explicit transaction
if concurrent DDL could change the schema between inspection queries.

```cpp
#include <refql/sqlite/schema.hpp>
#include <iostream>

struct item
{
    [[=refql::primary_key{}]] int id;
    [[=refql::unique{}]] std::string name;
};

int main()
{
    using namespace refql::sqlite;
    auto db = connection::open(":memory:");
    if (!db || !db->execute("CREATE TABLE item(id INT NOT NULL PRIMARY KEY, name TEXT NOT NULL UNIQUE)"))
        return 1;

    auto report = validate_table<item>(*db);
    if (!report) {
        std::cerr << report.error().message << '\n';
        return 1;
    }
    for (const auto& issue : report->issues)
        std::cerr << report->table << '.' << issue.column << " expected "
                  << issue.expected << ", found " << issue.actual << '\n';
    return report->valid() ? 0 : 2;
}
```

A missing table is a successful inspection with a `missing_table` issue.
Database or decoding failures return an unexpected error. A `schema_report`
owns its table name and issues and can outlive the connection. Each issue has
a `schema_issue_kind`, a column name (empty for table-wide issues), and
expected and actual descriptions. `valid()` means the issue list is empty.

For several tables, call `refql::validate_schema<T, U, ...>(db, mode)`.
The [multi-table report](MAINTENANCE.md#check-the-tables-an-operation-needs)
keeps each table's issues in request order. Both APIs have the same
comparison rules and transaction behaviour.

## Comparison rules

The default `validation_mode::exact` checks the structure described by the
[entity and its codecs](SCHEMA.md). It ignores column order and the physical names of annotation-generated indexes.
Persisted column names match exactly, as they do for record decoding.
A simple unique index satisfies a single-column UNIQUE declaration.

| Property | Exact | Compatible |
|---|---|---|
| Declared type | Same spelling after uppercasing | Same SQLite affinity for non-key columns, exact spelling for primary keys |
| Extra columns | Report all | Allow ordinary non-key columns that are nullable or have defaults |
| Extra supported non-unique indexes, including composite indexes | Report all | Allow |
| Required columns, nullability, primary keys, uniqueness, declared indexes | Must match | Must match |
| Foreign-key columns, explicit targets and actions | Must match | Must match |

Pass `validation_mode::compatible` as the second argument to opt in. Both
modes distinguish `INT PRIMARY KEY` from SQLite's rowid alias
`INTEGER PRIMARY KEY`. For generated keys, both modes accept the rowid
alias with or without explicit NOT NULL. A separate primary key index
disqualifies an apparent alias such as `INTEGER PRIMARY KEY DESC`. The report
does not distinguish AUTOINCREMENT reuse policy. When extra columns are present, explicitly select and
insert the mapped columns. Full-record decoding still requires exactly those
columns. The codec checks on actual database values still apply.

Both modes report unsupported definitions for views, virtual tables, STRICT
and WITHOUT ROWID tables, hidden virtual-table columns, unmapped generated
columns, repeated scalar foreign keys on one column and non-BINARY
collations. [Named indexes and CHECKs](CONSTRAINTS.md#inspect-and-validate)
are matched by name and compared using resolved expression trees. Both modes check the order of
[primary, unique and foreign key groups](COMPOSITE_KEYS.md), including
each referenced column and the actions of each foreign key.
Single-column `indexed{}` declarations require ascending order. Both modes check the positions
and directions of all declared [composite indexes](SCHEMA.md#composite-indexes). If a relationship is expected or
declared, disabled enforcement on the connection is also an issue.

## Scope of verification

Inspection uses SQLite's [table_list](https://www.sqlite.org/pragma.html#pragma_table_list)
(available from SQLite 3.37), table_xinfo, index_list, index_xinfo and
foreign_key_list. Table names are bound parameters. It compares the
properties above using catalog queries. Mapped [defaults and generated
columns](DEFAULTS.md#inspect-and-validate) also use the schema expression
parser. SQLite generation formulas are extracted from the CREATE text. It cannot certify
equivalence of arbitrary DDL, including triggers, unindexed
collations, conflict policies or foreign-key deferral. Validate each parent
table separately. To check for existing orphaned rows, call
[refql::sqlite::check_foreign_keys(db)](MAINTENANCE.md#scan-foreign-keys-explicitly)
explicitly.

See the [integration tests](../tests/schema/validation.cpp) for examples of
drift, read-only inspection and compatibility.
