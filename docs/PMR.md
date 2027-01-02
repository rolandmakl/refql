# Caller-owned memory resources

Use an explicit resource for large, owning results whose rows share a
lifetime. The default operations keep their original result types and
allocators. C++20 drivers support standalone PMR codecs. C++26 mapping
adds generated records and execution options. See the [custom type
guide](#custom-allocator-aware-codecs) and [measurements](#measurements).

## Names and headers

Include `<refql/pmr/types.hpp>` for the C++20 container and allocator
names. Both backend PMR codec headers also include it. These names denote
the standard library types, so existing codecs and allocator-aware domain
types work without conversions.

| refql name | Standard library type |
|---|---|
| `refql::pmr::string` | `std::pmr::string` |
| `refql::pmr::vector<T>` | `std::pmr::vector<T>` |
| `refql::pmr::bytes` | `std::pmr::vector<std::byte>` |
| `refql::pmr::polymorphic_allocator<T>` | `std::pmr::polymorphic_allocator<T>` |

For reflected mapping, use the following names. The previous spellings
remain available for existing code.

| Current name | Previous name | Header |
|---|---|---|
| `refql::pmr::memory_resource` | `refql::memory_resource` | `<refql/pmr.hpp>` |
| `refql::pmr::record<T>` | `refql::pmr_record<T>` | `<refql/pmr.hpp>` |
| `refql::pmr::record_decoder<T>` | `refql::pmr_record_decoder<T>` | `<refql/pmr.hpp>` |
| `refql::pmr::materialize` | `refql::materialize_pmr` | `<refql/pmr.hpp>` |
| `refql::pmr::result_t<T>` | `refql::pmr_result_t<T>` | `<refql/relationships.hpp>` |

`refql::pmr::memory_resource` is the execution option. It holds a reference
to a `std::pmr::memory_resource` and an optional row capacity hint. Custom
codecs continue to receive the underlying `std::pmr::memory_resource&`.

## Copying a record

Include `<refql/pmr.hpp>`. Given a record `T`, `refql::pmr::record<T>` is a
generated aggregate with the C++ names of the persisted members, in
declaration order. It excludes transient fields. Renaming a SQL column
does not rename the corresponding C++ member. Use the original type for
SQL metadata, constraints and query construction.

| Member of T | Member of the generated aggregate |
|---|---|
| `std::string` | `refql::pmr::string` |
| `std::vector<std::byte>` | `refql::pmr::bytes` |
| [`refql::json`](JSON.md) | `refql::pmr::json` |
| [`refql::jsonb`](JSON.md) | `refql::pmr::jsonb` |
| `std::optional<U>` | Optional of the transformed value |
| Allocator-aware domain members | Same type, constructed with the supplied resource |
| Other members | Same type and ordinary copy semantics |

`refql::pmr::materialize(input, resource)` accepts an original record, its
[borrowed view](BORROWED_VIEWS.md) or an existing PMR copy. C++26
reflection determines the member list and output types at compile time.
At runtime each text and byte container is constructed directly with
the supplied allocator. This also applies to engaged optionals and
empty values. A custom codec value remains a single field. Its codec and
allocator constructors control its internal storage.

```cpp
#include <refql/pmr.hpp>
#include <refql/query.hpp>

struct document
{
    int id;
    std::string title;
    std::optional<std::vector<std::byte>> payload;
};

refql::result<void> collect(auto& db, auto&& consume)
{
    std::pmr::monotonic_buffer_resource arena;
    refql::pmr::vector<refql::pmr::record<document>> rows{&arena};
    auto status = refql::for_each_view(db, refql::select<document>(),
        [&](const refql::view_t<document>& row) {
            rows.push_back(refql::pmr::materialize(row, arena));
        });
    if (!status)
        return status;
    consume(rows);
    return {};
}
```

This example copies each row while its borrowed data is valid. The
consumer can read all the rows after the cursor closes. If the count is
known, call `rows.reserve(count)` before traversal. An arena retains old
vector buffers when the vector grows.

## Using a resource for query results

Include `<refql/pmr.hpp>`, your backend umbrella header and its PMR
codec header, for example `<refql/sqlite.hpp>` and `<refql/sqlite/pmr.hpp>`.
For PostgreSQL use `<refql/postgres.hpp>` and `<refql/postgres/pmr.hpp>`.
The query still names the original entity. Supply the resource at execution.

```cpp
std::pmr::monotonic_buffer_resource arena;
refql::pmr::memory_resource memory{arena, 1000};  // optional row capacity hint
auto query = refql::select<document>().limit(1000);
auto records = refql::execute(db, query, memory);
if (records) {
    for (const auto& doc : *records)
        consume(doc.title);
}
```

The result contains a `refql::pmr::vector<refql::pmr::record<document>>`.
The hint reserves space for the outer result. Only the query's `limit`
restricts the row count. Prefer a trusted estimate when using a monotonic
arena on SQLite. PostgreSQL's buffered path already knows the exact count.
Omit the option for the original entity and ordinary vector.

| Operation | Effect of the option |
|---|---|
| `find<T>(db, key, memory)`, `first(db, q, memory)`, `one(db, q, memory)` | An optional owning record or projected value. The usual cardinality checks apply. |
| `list<T>(db, memory)`, `find_many<T>(db, keys, memory, policy)` | PMR vector. Bulk lookup preserves order, repeated keys and missing rows. The policy is optional. |
| `insert_many(db, objects, memory, policy)` | PMR vector of the original key type. The key's internal storage keeps its existing contract, including composite keys. |
| `execute(db, q, memory)` | Eager SELECT or RETURNING. Scalars and tuple elements use the transformed field types. Named and mapped projections use generated records. |
| `execute_batch(db, q, memory)` | PMR blocks of runtime-selected values with the existing field and slot lookup rules. |
| `stream(db, q, memory)` | Each decoded row owns its values. PostgreSQL also accepts a trailing `chunked{n}` option. |
| `plan.execute(q, memory)`, `plan.execute_batch(q, memory)`, `plan.stream(q, memory)` | The prepared handle retains its shape checks. Each invocation can use a different resource. Prepared CRUD follows the corresponding input order. |
| `memory.decoder<T>()` | Reusable raw-row decoder. Call `decode(row)` for each row. A new execution refreshes the column positions. |

Runtime projection cells and their text and byte payloads use the same
resource. Use `get_ref` to borrow a field or `std::move(row).take(slot)`
to move it out. `get` and batch view `own()` make ordinary copies and
follow standard allocator copy rules. A dynamic stream owns the projection
layout it needs after the query is gone.

The option covers result storage. SQL construction, parameters, query
metadata, driver buffers, error objects and worker queues keep their
existing allocators. Single-key insertion, count-only writes and borrowed
callbacks need no new option. A resource failure can occur after a write
has reached the database. Use an explicit transaction when aborting the
whole operation must undo earlier changes.

## Async results

Include `<refql/async/mapping.hpp>`. Pass the same option after the input
to the async CRUD and query helpers. For a stream it follows the delivery
options. For example, with a pool named `workers` and a synchronized resource
that outlives it, use `refql::async::stream(workers, query, {.capacity = 8}, memory)`.

The worker copies the option and borrows the resource. **Declare the
resource before the pool** and keep it through worker shutdown and the
last result, callback, future or coroutine using that data. Dropping a
handle or requesting cancellation does not join a running worker.
Use `std::pmr::synchronized_pool_resource` for concurrent allocation and
destruction. A monotonic arena and an unsynchronized pool require exclusive
access. Bounded delivery limits queued rows, while a monotonic resource
retains every allocation until release. A pool can reuse storage from
consumed rows. Allocation exceptions propagate through `get()` or the
await point.

## Lifetime and allocation rules

The caller owns the resource and any backing storage. **Destroy the
containers and records before releasing or destroying their resource.**
In the example, reverse declaration order destroys the vector first.
The consumer must finish with its data before `collect` returns.

An ordinary copy of a PMR container can select the default resource.
Assignment can retain the destination allocator. A PMR vector alone
does not propagate its allocator into members of an ordinary aggregate.
Use `refql::pmr::materialize(record, destination)` for an explicit deep copy of
the supported fields into a different resource. Reserve before inserting
records if custom members could cause the vector to copy on relocation.

For a fixed budget, supply an initial buffer with
`std::pmr::null_memory_resource()` as the upstream resource. Exhaustion
propagates `std::bad_alloc`. The bound covers only allocations routed to
that resource. The library leaves the process default resource alone.
The caller must synchronize access if a resource is shared across threads.

## C++20 codecs

Include `<refql/sqlite/pmr.hpp>` or `<refql/postgres/pmr.hpp>`.
Both support `bind_value` and `read_value` for PMR text, bytes and their
nullable equivalents. A SQLite row can supply both fields directly.

```cpp
auto title = refql::sqlite::read_value<refql::pmr::string>(row, 0, arena);
auto data = refql::sqlite::read_value<std::optional<refql::pmr::bytes>>(row, 1, arena);
```

The two-argument codec read uses the current default PMR resource.
The explicit overload copies checked column data directly into the
specified resource. NULL and empty values remain distinct. SQLite
retains its storage-class and row-lifetime checks. PostgreSQL validates
the binary type and rejects embedded NUL in text parameters. Parameter
storage remains driver-owned. See the [common tests](../tests/mapping/pmr.cpp),
[driver checks](../tests/shared/pmr_codec.hpp) and
[live view copies](../tests/shared/views.hpp).

## Custom allocator-aware codecs

The [complete example](../tests/shared/pmr_domain.hpp) runs in the C++20
driver tests and the [mapped tests](../tests/query/pmr_mapping.cpp).
Start with an owning type. A nested `allocator_type` lets the standard
library recognize the allocator protocol. A trailing allocator constructor
must exist for each construction form you use, including copies and
moves into a different resource. The alternative leading form starts
with `std::allocator_arg_t, allocator_type`.

```cpp
struct label
{
    using allocator_type = std::pmr::polymorphic_allocator<>;
    std::pmr::string text;

    explicit label(allocator_type alloc = {}) : text(alloc) {}
    label(std::string_view value, allocator_type alloc = {}) : text(value, alloc) {}
    label(const label& other, allocator_type alloc) : text(other.text, alloc) {}
    label(label&& other, allocator_type alloc) : text(std::move(other.text), alloc) {}

    allocator_type get_allocator() const { return text.get_allocator(); }
};

static_assert(std::uses_allocator_v<label, label::allocator_type>);
```

Pass the allocator to **every** owning member. Keep the ordinary copy and
move operations available. The two allocator-extended constructors above
require a second argument, so the compiler still generates ordinary moves.
Prefer a nonthrowing ordinary move to let growing vectors move the objects
without copying them to the default resource. C++20
`std::make_obj_using_allocator<label>(label::allocator_type{&arena}, original)`
selects the allocator-extended copy. `refql::pmr::materialize` uses that protocol
for allocator-aware domain fields.

Keep the normal codec specialization for schema mapping, binding and
ordinary reads. Add a resource overload in that same specialization to
construct directly from validated column data. SQLite delegates its
storage-class and lifetime checks to `row.text`.

```cpp
namespace refql::sqlite {
template<> struct codec<label>
{
    static constexpr auto storage = storage_class::text;
    static result<void> bind(statement& stmt, int i, const label& value)
    {
        return codec<std::pmr::string>::bind(stmt, i, value.text);
    }
    static result<label> read(const row_view& row, int i, std::pmr::memory_resource& resource)
    {
        return row.text(i).transform([&](std::string_view bytes) { return label(bytes, &resource); });
    }
    static result<label> read(const row_view& row, int i)
    {
        return read(row, i, *std::pmr::get_default_resource());
    }
};
}
```

PostgreSQL validates the binary type before calling `decode`. Reusing
the PMR text encoder preserves the embedded-NUL check.

```cpp
namespace refql::postgres {
template<> struct codec<label>
{
    static constexpr auto type = data_type::text;
    static result<std::string> encode(const label& value)
    {
        return codec<std::pmr::string>::encode(value.text);
    }
    static result<label> decode(std::string_view bytes, std::pmr::memory_resource& resource)
    {
        return label(bytes, &resource);
    }
    static result<label> decode(std::string_view bytes)
    {
        return decode(bytes, *std::pmr::get_default_resource());
    }
};
}
```

Define the specialization before instantiating the mapping. A member such
as `std::optional<label> name` keeps that type in the generated record.
The drivers handle SQL NULL before invoking the custom resource overload.
For a driver-only read, use `read_value<std::optional<label>>(row, index, arena)`
in the backend namespace. For an entity or projection, pass
`refql::pmr::memory_resource{arena}` to execution and verify
`name->get_allocator().resource() == &arena` on an engaged result.

If an allocator-aware type only has the ordinary codec, mapped execution
decodes it first and makes an allocator-extended copy. Providing the
resource overload avoids that temporary allocation. A domain type with
neither customization keeps its ordinary storage semantics. A codec must
copy any borrowed column bytes it needs before returning.

## Measurements

Run `./dev sqlite benchmark-pmr` and `./dev postgres benchmark-pmr`.
The [benchmark](../benchmarks/pmr.cpp) writes samples in `pmr.csv`,
medians in `pmr.json` and build details in `environment.json` under
`build/docker/<backend>-gcc-16.2/tools/benchmark-pmr/`.

The fixture has 100,000 rows ordered by integer ID. Numeric rows add
one integer, short rows add a five-character string, text rows add
64 and 128 characters plus 96 characters on alternate rows, and binary
rows add a 512-byte BLOB. Each run verifies the result. Times below are
median wall milliseconds over nine interleaved repetitions in GCC 16.2
Release. The total is the median of each run's construction and teardown
sum. Validation time is excluded.

### End-to-end results

Each case executes the same ordered SELECT and destroys its result. The
ordinary column is the default from the same run. Arena and pool use a
100,000-row hint. The no-hint case uses the same monotonic resource with
the backend's normal reservation behavior. The pool is unsynchronized
and used from one thread. All figures include resource teardown.

| Backend | Shape | Ordinary (ms) | Arena (ms) | Arena without hint (ms) | Pool (ms) |
|---|---|---:|---:|---:|---:|
| SQLite | Numeric | 28.64 | 27.14 | 27.93 | 27.10 |
| SQLite | Short text | 34.33 | 34.38 | 35.39 | 33.67 |
| SQLite | Long text | 76.87 | 68.95 | 73.17 | 75.17 |
| SQLite | BLOB | 102.72 | 104.49 | 93.99 | 99.57 |
| PostgreSQL | Numeric | 42.11 | 42.15 | 42.59 | 42.19 |
| PostgreSQL | Short text | 43.29 | 44.74 | 43.41 | 43.63 |
| PostgreSQL | Long text | 112.14 | 98.78 | 101.98 | 108.42 |
| PostgreSQL | BLOB | 116.66 | 111.37 | 103.86 | 109.45 |

For long text the reserved arena reduced median elapsed time by **10.3%
on SQLite** and **11.9% on PostgreSQL**. Its 250,001 client requests
required 24 upstream allocations. SQLite's peak upstream usage rose
from 48.07 MB to 116.36 MB when the hint was omitted. PostgreSQL already
reserves the buffered count and used 48.07 MB in both cases.

BLOB results varied more. With the reserved arena SQLite took 1.7% longer
and PostgreSQL took 4.5% less time. The two PostgreSQL arena cases had
the same allocation counts and peak memory, so their timing spread gives
a sense of run variability. Small differences in this single local run
are weak evidence for choosing a resource. Use an arena when a group of
allocation-heavy results can be released together and the higher peak
fits the application's memory budget.

### Phase 1 query baseline

The ordinary eager SELECT includes SQL execution, retrieval and decoding,
followed by destruction of the result. SQLite runs in memory. PostgreSQL
uses a disposable loopback server. The storage inventory counts live
container buffers, including vector capacity and string terminators.
Inline strings contribute no separate allocation. It excludes temporary
allocations already freed, driver buffers, server memory and heap overhead.
There is no global allocator replacement.

| Shape | SQLite total (ms) | PostgreSQL total (ms) | Live buffers | SQLite retained (MB) | PostgreSQL retained (MB) |
|---|---:|---:|---:|---:|---:|
| Numeric | 26.60 | 40.17 | 1 | 1.05 | 0.80 |
| Short text | 34.74 | 43.74 | 1 | 5.24 | 4.00 |
| Long text | 79.35 | 134.35 | 250,001 | 38.93 | 35.45 |
| BLOB | 97.09 | 115.63 | 100,001 | 55.39 | 54.40 |

PostgreSQL can reserve the exact row count. The SQLite vector grew to
131,072 slots. MB denotes 1,000,000 bytes.

### Isolated materialization

Each process also copies its already decoded fixture into a fresh output
vector. This isolates allocation, copying and destruction from database
I/O. The two runs have the same C++ workload and can differ with heap
state and machine load. These timings cannot establish an end-to-end
query speedup. Each strategy reserves 100,000 slots unless marked growing.

| Shape | Output | SQLite fixture (ms) | PostgreSQL fixture (ms) |
|---|---|---:|---:|
| Numeric | Ordinary | 0.043 | 0.114 |
| Numeric | PMR new/delete | 0.041 | 0.041 |
| Numeric | PMR pool | 0.031 | 0.033 |
| Numeric | PMR arena | 0.032 | 0.033 |
| Numeric | Ordinary growing | 0.076 | 0.347 |
| Numeric | PMR arena growing | 0.223 | 0.312 |
| Short text | Ordinary | 0.652 | 0.970 |
| Short text | PMR new/delete | 0.882 | 0.733 |
| Short text | PMR pool | 0.686 | 0.845 |
| Short text | PMR arena | 0.818 | 0.778 |
| Short text | Ordinary growing | 1.449 | 1.167 |
| Short text | PMR arena growing | 1.691 | 2.026 |
| Long text | Ordinary | 13.203 | 17.657 |
| Long text | PMR new/delete | 13.479 | 15.771 |
| Long text | PMR pool | 11.621 | 12.698 |
| Long text | PMR arena | 5.073 | 7.697 |
| Long text | Ordinary growing | 14.085 | 20.078 |
| Long text | PMR arena growing | 13.575 | 13.807 |
| BLOB | Ordinary | 17.513 | 10.000 |
| BLOB | PMR new/delete | 20.109 | 8.623 |
| BLOB | PMR pool | 13.740 | 8.202 |
| BLOB | PMR arena | 10.489 | 6.295 |
| BLOB | Ordinary growing | 18.509 | 8.725 |
| BLOB | PMR arena growing | 11.827 | 8.693 |

### Allocation trade-offs

A separate untimed pass places [counting resources](../benchmarks/common/counting_resource.hpp)
above and below the selected PMR strategy. The first counts vector and
member requests. The second counts calls to the heap resource and tracks
peak outstanding bytes. These counts matched across both processes.
New/delete is the control with the same PMR record layout. The pool uses
`unsynchronized_pool_resource`. The arena uses `monotonic_buffer_resource`
with no initial buffer. All resources are fresh per result.

| Shape | Strategy | Client requests | Upstream allocations | Peak upstream MB |
|---|---|---:|---:|---:|
| Long text | New/delete | 250,001 | 250,001 | 37.85 |
| Long text | Pool | 250,001 | 57 | 51.38 |
| Long text | Arena | 250,001 | 24 | 48.07 |
| Long text | Arena growing | 250,018 | 27 | 116.36 |
| BLOB | New/delete | 100,001 | 100,001 | 55.20 |
| BLOB | Pool | 100,001 | 22 | 61.68 |
| BLOB | Arena | 100,001 | 25 | 55.71 |
| BLOB | Arena growing | 100,018 | 26 | 77.57 |

For long text in the SQLite fixture, median construction fell from
6.21 to 4.10 ms and destruction from 6.58 to 0.79 ms with a reserved
arena. On the PostgreSQL fixture, construction fell from 8.20 to
6.56 ms and destruction from 8.66 to 1.11 ms. Individual phase medians
need not sum to the median total.

**A good candidate for an arena is a large text or BLOB result with a
known size and a shared lifetime.** For short strings
and numeric rows the reserved ordinary result already needed one buffer.
With an unknown count, a growing arena can retain substantial unused
space. Measure that trade-off before using it for an unbounded scan.
