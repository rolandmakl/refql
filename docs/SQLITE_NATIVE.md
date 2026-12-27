# Native SQLite operations

Include `<refql/sqlite.hpp>` and link `refql::sqlite`. The driver uses its
existing C++23 `refql::result<T>` contract. The two reflected conveniences
below use C++26 and `refql::sqlite_mapping`. All functions in this guide
belong to `refql::sqlite`. Run `./dev sqlite test` to exercise them.

## Access and configuration

```cpp
namespace sql = refql::sqlite;
using namespace std::chrono_literals;

auto db = sql::connection::open("library.db", {
    .access = sql::access_mode::read_write,
    .busy_timeout = 250ms
});
```

The [one-argument open](SQLITE.md) retains SQLite's normal read/write or
create behavior, including the historical fallback to read-only access.
With an explicit `open_options` object both writable modes require actual
write access. `read_only` and `read_write` require an existing file.
`read_write_create` is the option default. Foreign key enforcement remains
enabled and verified. Setting `uri = true` requests SQLite URI parsing.
The default leaves the library's global URI policy in effect. Use trusted
paths. [SQLite open flags](https://www.sqlite.org/c3ref/open.html)

Use `db->filename()`, `read_only()`, `autocommit()`, `changes()`,
`total_changes()` and `last_insert_rowid()` for connection-local observations.
The last rowid can change on subsequent writes and is independent of
transaction commit. Generated-key CRUD retains its existing semantics.
`version()`, `compile_options()` and `threadsafe()` describe the linked
SQLite build. The latter reports the SQLite mutex build option. Keep
each connection and dependent resource on one thread.

[Configuration](../include/refql/sqlite/configuration.hpp) uses paired
`get_*` and `set_*` operations, each returning a checked result.

| Setting | Meaning |
|---|---|
| `journal_mode` | Main database. The setter verifies the effective mode. WAL persists across reopen. |
| `synchronous` | Main database durability level on this connection |
| `temp_store` | Temporary storage preference. Changing it can drop existing temporary objects. |
| `cache_size` | Pages when positive, approximate KiB when negative |
| `busy_timeout` | Nonnegative milliseconds fitting SQLite's integer range. Zero disables waiting. Setting it replaces any native busy handler. |
| `wal_autocheckpoint` | Nonnegative page threshold. Zero disables automatic checkpoints. |

No setting above is changed on ordinary open. A timeout uses SQLite's own
lock handling. The driver never retries application statements.
`checkpoint(db, mode)` defaults to passive and also accepts full, restart
and truncate. The report contains WAL frames and checkpointed frames.
SQLite can report −1 for both on a database outside WAL mode. A partial
passive checkpoint can succeed. See [PRAGMAs](https://www.sqlite.org/pragma.html)
and [checkpoint behavior](https://www.sqlite.org/c3ref/wal_checkpoint_v2.html).

## Diagnostics and maintenance

- `quick_check(db)` and `integrity_check(db)` return a report with `valid()`
  and a vector of issues. SQL failures use the error channel. Foreign-key
  violations require [a separate check](MAINTENANCE.md).
- `analyze(db)`, `optimize(db)`, `vacuum(db)` and `vacuum_into(db, path)`
  explicitly operate on main. SQLite requires an empty or new output file.
- `attach(db, path, name)`, `detach(db, name)` and `list_databases(db)`
  manage attached databases. Both path and name are bound. The common
  mapped operations still target main.
- `stmt.statistics(true)` reads and resets counters for full scans,
  sorting, automatic indexes, VM steps, repreparation and runs. Memory
  usage is a current byte count. Omit the argument to keep the counters.
- `explain_query_plan(db, sql)` returns owning rows of ID, parent ID and
  detail. The raw SQL overload leaves any placeholders NULL. With reflection,
  `explain_query_plan(db, query)` renders typed, dynamic and compound SELECTs
  and binds their actual operands. The plan text is for diagnostics and can
  change with SQLite versions. See the [mapping tests](../tests/query/sqlite_native.cpp).

## Online backup and restore

```cpp
refql::result<void> copy_main(sql::connection& from, sql::connection& to)
{
    auto copy = sql::backup::start(from, to);
    if (!copy)
        return std::unexpected(copy.error());
    while (!copy->done()) {
        auto progress = copy->step(128);
        if (!progress)
            return std::unexpected(progress.error());
    }
    return copy->finish();
}
```

The destination's contents are replaced. To restore, pass the saved
database as the source. Use distinct database files and an idle destination.
The move-only backup retains both sessions. During the copy the destination
rejects operations and hides its handle. Never use a previously borrowed
destination pointer. The source remains available between steps. Progress
reports pages remaining and total pages at the last step. Concurrent writes
can change those counts. The caller decides how to handle busy or locked
errors. Finish explicitly to observe cleanup errors. Finishing early or
destroying an incomplete backup abandons the copy.
[SQLite backup API](https://www.sqlite.org/c3ref/backup_finish.html)

## Incremental BLOBs

```cpp
auto part = sql::open_blob(db, "documents", "bytes", rowid);
std::array<std::byte, 4096> buffer;
if (part) {
    auto length = part->size();
    if (length && *length >= 4096) {
        auto status = part->read(0, buffer);
        // Consume buffer only after a successful read.
    }
}
```

Pass `blob_access::read_write` to enable `write(offset, span)`. The size
is fixed. Allocate space with `zeroblob` when inserting. `reopen(rowid)`
retargets the same column and closes the handle on failure. A row change
can invalidate a live handle. The move-only object retains the session.
Call `close()` to observe errors including an implicit SQLite commit of a
write outside an explicit transaction. [SQLite BLOB restrictions](https://www.sqlite.org/c3ref/blob_open.html)
apply, including ordinary rowid tables and restrictions on indexed columns.

The reflected overload `open_blob(db, refql::field<^^document::bytes>, rowid)`
requires BLOB storage and resolves annotated names. Pass the actual SQLite
rowid. A mapped key can differ from the rowid.

## Subscriptions

`progress_handler(db, token, interval)` polls a C++20 `std::stop_token`
on the owner thread. Another thread can request a stop. The default interval
is 1,000 virtual machine instructions. The callback overload
`progress_handler(db, interval, callback)` continues on true. A stop
request interrupts SQLite cooperatively. It does not impose a lock deadline.

Each [hook](../include/refql/sqlite/hooks.hpp) returns a move-only subscription.
Keep it alive for the desired scope. It retains the connection and unregisters
on destruction. Each kind has one slot. A duplicate refql registration fails.
Installing a hook replaces any native callback of that kind. Do not mix
registration mechanisms or reenter the connection, destroy the subscription
or modify its registration inside a callback. Callback views expire on return.

| Hook | Callback |
|---|---|
| `trace` | Statement text as a UTF-8 string view, potentially sensitive |
| `update_hook` | `change_event` with operation, database, table and rowid |
| `commit_hook` | Return true to allow commit, false to veto it |
| `rollback_hook` | Observe a rollback |

Row notifications can precede rollback. SQLite skips some notifications,
including truncate-optimized deletes and WITHOUT ROWID tables. See
[SQLite update hooks](https://www.sqlite.org/c3ref/update_hook.html).
Exceptions set `subscription::failed()`. For progress or commit callbacks
they also interrupt or veto the operation.

## SQL functions and collations

```cpp
auto status = sql::create_function(db, "echo_value",
    [](sql::function_args args) -> refql::result<sql::sql_value> {
        return args.front();
    }, {.arity = 1, .deterministic = true});
```

`function_args` borrows a contiguous array of owning `sql_value` variants
for one invocation. Alternatives are `std::monostate` for NULL, signed
64-bit integer, double, string and byte vector. Specify arity when indexing
arguments. The default accepts variable arity. Functions default to direct-only
use with no determinism promise. The `refql_` prefix is reserved.
Exceptions become SQLite errors.

`create_aggregate<State>(db, name, step, value, options)` default-constructs
one state per group. The step accepts `State&` and arguments and returns
`result<void>`. The value callback reads `const State&` and produces
`result<sql_value>`. For `create_window_function<State>`, supply an inverse
step between step and value. The value callback can run repeatedly.
`create_collation` requires a nonthrowing total order over two UTF-8 views,
returning a negative, zero or positive integer. SQLite owns registrations
until replacement or close. Capture state by value or ensure its lifetime
covers the registration. See [working examples](../tests/sqlite/functions.cpp).

## Optional capabilities

`features(db)` inspects available functions and modules and reports which
optional APIs were found at build time. Check individual operation results
even when the capability exists. No optional module is loaded on open.

- `serialize(db)` copies main into an owning byte vector. `deserialize(image)`
  copies a trusted, complete SQLite snapshot into a fresh memory connection.
  An empty image creates an empty database. The private copy of a WAL
  snapshot is normalized for the [in-memory VFS](https://www.sqlite.org/c3ref/deserialize.html).
  A standalone file with missing WAL pages is not a complete snapshot.
- `create_fts5(db, table, columns)` creates an FTS5 virtual table.
  `search_fts5(db, table, match, limit)` returns rowids and ranks ordered
  by rank then rowid. The bound match expression uses FTS5 search syntax.
- `json_valid(db, text)` validates JSON text. `json(db, input)`,
  `jsonb(db, input)` and `json_extract(db, input, path)` accept text or
  a byte span. JSONB requires engine support. Extract returns `sql_value`.
  JSON null and a missing path both yield SQL NULL.
- `load_extension(db, path)` runs **trusted native code**. Use only a
  trusted application-selected library. It temporarily enables the C API
  and restores the previous setting without enabling SQL loading.
  [SQLite extension loading](https://www.sqlite.org/c3ref/load_extension.html)
- `register_module(db, name, methods, context)` copies a native
  `sqlite3_module` table and holds an optional shared context. Call
  `module_data(pAux)` in xCreate or xConnect. Implementors must obey the
  SQLite module ABI, keep code loaded and prevent exceptions escaping
  callbacks. See the [single-row virtual table](../tests/sqlite/extensions.cpp).
