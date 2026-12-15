# Backend operations and ADL (M5 and M6)

The application includes `<refql/crud.hpp>` and the backend header it uses,
such as `<refql/sqlite.hpp>`. The common [CRUD functions](CRUD.md) know the
entity type. The compiled operations know how to store and retrieve its values.

```mermaid
flowchart TD
    app["Application entity and connection"]
    subgraph common["refql · common headers"]
        api["insert · find · update · list · erase · select"]
        meta["entity_descriptor&lt;T&gt; · key_type_t&lt;T&gt;"]
        req["table_metadata + operation callbacks"]
        api --> meta --> req
    end
    app --> api
    req --> adl{"ADL at compile time"}
    subgraph sqlite["librefql-sqlite · compiled C++23"]
        op["sqlite::execute_insert and peers"]
        stmt["sqlite::connection · statement · row_view"]
        op --> stmt
    end
    adl --> op
    stmt --> lib["SQLite C library"]
    adl -. test only .-> memory["memory::execute_insert · execute_list"]
    memory --> data["vector of strings"]
```

## From a call to a compiled function

1. The caller instantiates `refql::insert(db, note)`. C++26 reflection finds
   the persisted members and key. The backend's `describe_table(db,
   std::type_identity<T>{})` checks the mapping and provides ordinary metadata.
2. The template creates two local lambdas. One visits the fields and calls
   `bind_value`. The other decodes the returned key with `read_value<K>`.
   An `if constexpr` inside the expansion statement omits a generated key
   even during compilation of the writer.
3. The template calls `execute_insert(db, {table, write, read_key})` unqualified.
   Argument-dependent lookup (ADL) finds overloads in the connection's
   namespace. For SQLite the selected declaration is equivalent to

   ```cpp
   namespace refql::sqlite {
   result<void> execute_insert(connection&, insert_request<statement, row_view>);
   }
   ```

4. The compiled [SQLite implementation](../src/sqlite/crud.cpp) builds its
   own SQL, prepares one native statement and invokes the callbacks. The
   ordinary function signature is the same for every application entity.
   The caller receives a typed `result<key_type_t<T>>`.

ADL predates C++17. Reflection supplies the member sequence and types that a
C++17 implementation would otherwise need to register. All runtime operands
stay ordinary C++ values. Backend selection uses the static connection type.
The generic interface requires neither a base class nor virtual dispatch.

## Request contract

[Operation requests](../include/refql/operations.hpp) contain a copy of
[table metadata](../include/refql/metadata.hpp) and borrowed callbacks. Names
and columns refer to static descriptor storage. The callback wrapper stores
a pointer to a named callable and a matching invocation function. It uses no
heap allocation and works in C++23. Each invocation is an indirect call.

A backend must finish synchronously and never retain the request, callable,
writer arguments or row views. Propagate callback failures. The caller owns
the input record and collects decoded keys and records by value. A backend
chooses its own writer and reader types. Binding slots start at one.

| Operation | Input | Successful output |
|---|---|---|
| `execute_insert` | Persisted fields in order, omit generated key | Invoke `read_key` once with key at column zero |
| `execute_find` | Key at slot one | Invoke `read` zero or one times |
| `execute_list` | Table metadata | Invoke `read` once per record |
| `execute_update` | Non-key fields in order, key last | Direct affected-row count |
| `execute_erase` | Key at slot one | Direct affected-row count |
| `execute_select` | Postfix description, predicate values, limit and offset | Invoke `read` once per matching result row |

[Typed](QUERY.md) and [dynamic queries](DYNAMIC.md) use the same callback
wrapper and ADL dispatch. The description uses persisted column indexes
and one-based parameter slots. A comparison consumes one slot. An `in`
node consumes `operand_count` consecutive slots starting at `operand_index`.
An empty list has both fields zero and evaluates to false. NULL tests and
Boolean operators take no slots. Paging values follow predicate operands,
limit first. SQLite checks the total against the connection's variable limit.

Dynamic binding visits a variant containing each persisted field's
underlying value type. The writer must support those types and signed
64-bit paging values. The query owns the backing storage for both spans
during the call. Rebuild compiled backends when updating the node layout.

The [C++23 range test](../tests/query/range.cpp) handles a bounded interval
without SQL or reflection.

Readers supply `read_record<T>` for complete records. SQLite reuses its
checked mapping and codecs. The [in-memory test](../tests/crud/dispatch.cpp)
demonstrates insert and list with a [separate C++23 translation unit](../tests/crud/memory.cpp),
a text-only writer and no SQLite linkage.

Schema operations use the same lookup rule. SQLite extends `table_metadata`
with its codec type names in `table_definition`. The compiled
`execute_create_table` and `execute_validate_table` overloads consume that
definition. CRUD takes only the common part. The SQLite schema preview,
native handles, transactions and raw SQL remain backend-specific.

## CMake boundaries

| Target | Contents |
|---|---|
| `refql::refql` | Common headers and C++26 reflection settings, also available as `refql::reflection` |
| `refql::sqlite` | C++23 driver and compiled CRUD and query overloads in `librefql-sqlite` |
| `refql::sqlite_mapping` | Compiled SQLite schema generation and validation, with both targets above linked publicly |

The [standalone consumer](../examples/basic/) links `refql::sqlite_mapping`.
Use a consistent C++ toolchain and standard library across the application
and compiled libraries. There is no plugin loader or stable cross-compiler ABI.
