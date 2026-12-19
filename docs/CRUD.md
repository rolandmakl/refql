# Automatic CRUD (M5)

Link `refql::sqlite_mapping` and include `<refql/crud.hpp>` and
`<refql/sqlite.hpp>`. The [standalone example](../examples/basic/main.cpp)
creates a table, inserts a note, loads and edits it, lists the result and
erases it. Build it from the repository root in the GCC 16.2 container.

```sh
cmake -S examples/basic -B /tmp/basic -G Ninja
cmake --build /tmp/basic
/tmp/basic/basic
```

The SQLite backend requires SQLite 3.37 or newer for schema inspection
and 64-bit change counts. Existing callers can still use
`refql::sqlite::create_table` and `refql::sqlite::validate_table` through the
SQLite schema header.

## Entity and key

```cpp
struct note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::string text;
};

static_assert(std::same_as<refql::key_type_t<note>, std::int64_t>);
```

A `refql::crud_entity` has one persisted primary key. SQLite additionally
requires a [mappable record](MAPPING.md). A keyless record remains usable
for raw mapping and schema operations. A key-only entity supports all
operations except update.

| Key annotation | INSERT | SQLite declaration for integer keys |
|---|---|---|
| `primary_key{}` | Bind the supplied key, including zero | `INT NOT NULL PRIMARY KEY` |
| `primary_key{.generated = true}` | Ignore the member and omit its column | `INTEGER NOT NULL PRIMARY KEY` |

Generated keys currently require `std::int64_t`. Caller-supplied keys may
also use other supported types, including strings. Both policies use
[RETURNING](https://www.sqlite.org/lang_returning.html) for the inserted key
and check statement completion. An insert yielding no row is an error.
A generated key alone uses `DEFAULT VALUES`. The default SQLite
[rowid allocator](https://www.sqlite.org/autoinc.html) allows reuse of IDs.
There is no AUTOINCREMENT or guarantee of contiguous values.

## Operations

The one-shot functions in `refql` borrow the connection for one synchronous
execution. SQLite prepares one statement per call. PostgreSQL sends the
SQL with its bound parameters. Each
`result<T>` carries either an owning value or an error. For example, after
creating the table with `refql::create_table<note>(db)` the caller can use

```cpp
auto id = refql::insert(db, note{.text = "Ada's draft"});
if (id) {
    auto found = refql::find<note>(db, *id);
    // !found means failure. An empty *found means no matching row.
}
```

| Call | Success value |
|---|---|
| `insert(db, object)` | `key_type_t<T>` for either key policy. The object stays unchanged. |
| `find<T>(db, key)` | `std::optional<T>`. Multiple matches are an error. |
| `list<T>(db)` | `std::vector<T>` in unspecified order. Empty table yields an empty vector. |
| `update(db, object)` | `std::int64_t` rows affected by writing every non-key persisted field for this key. |
| `erase<T>(db, key)` | `std::int64_t` rows affected by deleting this key. |

Find and erase accept the key type or an implicitly convertible argument
that supports list initialization without narrowing. For example, an
`int` may be used for a generated key. Assign the returned key explicitly
before updating a newly inserted object, or load the row with `find`.

SQLite reports [direct changes](https://www.sqlite.org/c3ref/changes.html).
A missing key normally gives zero for update and erase. A matching update
can count even when the values are unchanged. Cascades and trigger side
effects are excluded. The full count is returned even if an incompatible
schema allows multiple matches.

## Existing data and transactions

CRUD targets `main` with explicit columns and quoted identifiers. Transient
fields are skipped. [Validate existing tables](VALIDATION.md) explicitly
before relying on their constraints. CRUD never creates or migrates a table.
The backend binds values via [codecs](CODECS.md) and decodes each row before
advancing the statement. A row decoding failure fails the whole list.

Use the [transaction guard](SQLITE.md) for a batch. CRUD never starts a
transaction or retries. A returned key inside a transaction is provisional
until commit. Rolling back leaves the caller's C++ objects unchanged. A
failure while decoding a returned key can occur after SQLite has written
the row. Use a transaction when the write and successful decoding must
succeed together.

See [backend dispatch](BACKENDS.md) and the [integration tests](../tests/crud/crud.cpp).

## Preparing an operation for reuse

SQLite and PostgreSQL support explicit preparation for a fixed entity and
operation. Preparation contacts the database immediately and can fail.
The returned move-only operation owns its statement and retains the session.
It can outlive the connection wrapper. Destroy it before explicitly closing
the connection. Use one operation at a time on its session.

```cpp
refql::result<void> save_notes(auto& db, std::span<const note> notes)
{
    auto insert = refql::prepare_insert<note>(db);
    if (!insert)
        return std::unexpected(std::move(insert.error()));
    for (const note& value : notes) {
        auto key = insert->execute(value);
        if (!key)
            return std::unexpected(std::move(key.error()));
    }
    return {};
}
```

| Factory | Execute on the successful operation | Same result as |
|---|---|---|
| `prepare_insert<T>(db)` | `op.execute(object)` | `insert(db, object)` |
| `prepare_find<T>(db)` | `op.execute(key)` | `find<T>(db, key)` |
| `prepare_list<T>(db)` | `op.execute()` | `list<T>(db)` |
| `prepare_update<T>(db)` | `op.execute(object)` | `update(db, object)` |
| `prepare_erase<T>(db)` | `op.execute(key)` | `erase<T>(db, key)` |

Each call binds fresh values. SQLite resets the statement and clears
bindings even after a failed bind, read or step. PostgreSQL checks binary
parameter types against its named statement. After a server error in a
transaction, roll back the transaction or recover at an existing savepoint
before trying another operation. The application controls transactions,
retries and the lifetime of every prepared operation. Without an explicit
transaction an earlier successful insert can remain committed after a later
failure. Prepare again after changing the schema.
