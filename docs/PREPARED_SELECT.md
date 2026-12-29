# Prepared SELECTs

Use `refql::prepare_select(db, query)` when the same query runs repeatedly
with different values. Include `<refql/query.hpp>` and the selected backend
header. SQLite and PostgreSQL use the same API. See the [measurements](PREPARED_SELECT_PERFORMANCE.md)
for small pages, batches and streams.

## Example

```cpp
struct employee
{
    [[=refql::primary_key{}]] int id;
    int team;
    std::string name;
};

auto page(int team_id, int after, int count)
{
    constexpr auto id = refql::field<^^employee::id>;
    constexpr auto team = refql::field<^^employee::team>;
    return refql::select<employee>()
        .where(id > after && team == team_id)
        .order_by(id.ascending())
        .limit(count);
}

refql::result<std::vector<employee>> first_two_pages(auto& db, int team)
{
    auto first = page(team, 0, 20);
    auto prepared = refql::prepare_select(db, first);
    if (!prepared)
        return refql::unexpected(std::move(prepared.error()));
    auto rows = prepared->execute(first);
    if (!rows || rows->size() < 20)
        return rows;
    auto more = prepared->execute(page(team, rows->back().id, 20));
    if (!more)
        return more;
    rows->append_range(*more | std::views::as_rvalue);
    return rows;
}
```

This example assumes positive IDs. Preparation validates the structure
and prepares a native statement immediately. It does not execute the query
or retain the initial operands. Every execution takes a complete query.
The normal expression operators check value types and the query owns
its operands. In this example binding visits WHERE before LIMIT. Projection
operands precede the filter. Computed correlations bind after both branches.
A value codec can still fail at execution.

## What must match

The prepared operation accepts the original query type. For example, a
different typed field, comparison operator or result type normally fails
at compile time. Typed source roles and join edges are part of that type.
A dynamic builder can produce several structures of the same type.
The wrapper saves the runtime structure at preparation and checks it
before binding. No query or span into its storage needs to survive preparation.

| Change | Behavior |
|---|---|
| Different [window](ANALYTICS.md) offset, bucket count or ROWS distance | Bind the new checked value |
| Different window partition, ordering or frame edge kind | Prepare a separate statement |
| Changes inside a CTE, recursive branch, subquery or set operation | Apply the same rules in each branch |
| Different runtime expression field, operation or nested relationship filter structure | Prepare a separate statement |
| Different comparison operand or text length | Bind the new value |
| Different nonnegative LIMIT or OFFSET value | Bind it when that clause was prepared |
| Different IN elements with the same count | Bind new elements, preserving order |
| Different IN length, including a change to or from empty | Prepare a separate statement |
| Different predicate, NULL test, ordering, grouping, aggregate or HAVING structure | Prepare a separate statement |
| Different projection, including the order of runtime fields | Prepare a separate statement |

A runtime mismatch returns an error before executing the statement.
The operation remains available for a matching query. There is no implicit
statement cache, retry or transaction. If a database error aborts a
transaction, follow the backend's normal recovery rules.

## Results and lifetime

* `prepared->execute(query)` returns the same owning vector as
  [ordinary execution](QUERY.md), including scalar, tuple, named, joined,
  grouped and runtime projections.
* `prepared->execute_batch(query)` accepts [runtime field projections](DYNAMIC_PROJECTIONS.md#batch-execution).
  The returned batch owns its layout and data independently of the handle.
* `prepared->for_each_view(query, callback)` visits [borrowed rows](BORROWED_VIEWS.md)
  for entities and fixed output projections. It closes the cursor before returning.
* `prepared->stream(query)` returns a [move-only result set](STREAMING.md).
  The cursor owns the decoder and can outlive the operation, connection
  wrapper and query. Passing a disposable projected query with `std::move`
  transfers its projection after a successful open.

On PostgreSQL, `stream` and `for_each_view` also accept
[`postgres::chunked{n}`](STREAMING.md#postgresql-chunked-streaming)
as the final argument. The same plan can use a different size on each call.

A prepared operation is move-constructible and owns its native handle.
Serialize access to it and its session. An active stream blocks another
execution on that handle until exhaustion, close, failure or destruction.
Call `close()` to observe cleanup errors. SQLite retains the statement
and resets it and clears bindings when the stream ends. PostgreSQL reserves
the entire session and drains remaining results on close. Destroying a
PostgreSQL operation during streaming queues statement cleanup for that drain.
Use an explicit LIMIT when only a small prefix is needed.

## Dispatch

The two ADL call sites belong to the common C++26 headers. At compilation
the connection type selects the preparation overload. The returned handle
type selects the execution or streaming overload. The arrows below show
overload selection and data flow. Each instantiation uses one backend.

```mermaid
flowchart TB
    subgraph common["refql · common C++26 headers"]
        prepare["prepare_select · validate and describe"]
        prepADL{"ADL on connection<br/>prepare_select_handle"}
        operation["Move-only typed operation"]
        check["Check shape and create callbacks"]
        runADL{"ADL on handle<br/>execute_select or open_select"}
        decode["Typed collector or result set"]
        prepare --> prepADL
        operation --> check --> runADL
    end
    subgraph sqlite["librefql-sqlite · compiled C++20"]
        sqPrep["Render SQL and prepare SQLite statement"]
        sqRun["Bind and step · reset and clear on release"]
    end
    subgraph postgres["librefql-postgres · compiled C++20"]
        pgPrep["Render SQL and prepare named statement"]
        pgRun["Execute prepared or stream single rows or chunks"]
    end
    prepADL --> sqPrep
    prepADL --> pgPrep
    sqPrep -->|statement| operation
    pgPrep -->|prepared_statement| operation
    runADL --> sqRun
    runADL --> pgRun
    sqRun --> decode
    pgRun --> decode
```

The [common wrapper](../include/refql/query/prepared_select.hpp) shares
[execution code](../include/refql/query/execution.hpp) with one-shot
queries. A fresh decoder resolves mapped columns for each execution.
The [range backend](../tests/query/range.cpp) demonstrates eager preparation
without SQL or a stream implementation. See the [shared contract tests](../tests/shared/prepared_select.hpp).
