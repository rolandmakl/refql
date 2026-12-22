# Composable execution policies

A policy is a value passed to an operation. Its type tells the compiler
which setting it supplies. Its fields can come from runtime configuration.
Constructing or combining policies performs no database I/O.

## Grouping inserts on either backend

```cpp
auto options = refql::without_keys | refql::batch_size{256};
auto count = refql::insert_many(db, events, options);
static_assert(std::same_as<decltype(count), refql::result<std::int64_t>>);
```

The policy types choose the result at compile time. The maximum row count
can come from runtime configuration. Reversing the operands gives the
same result type and behavior. [Group sizing](CRUD.md#choosing-a-group-size)
also works for prepared inserts. Omit `without_keys` to return a vector
of keys, in which case sizing requires matchable supplied keys.

`without_keys` and `sqlite::rowid_keys{}` both use the common
`refql::key_retrieval` category, so combining them fails at composition.
Different categories can still be incompatible. For example, a pipeline
window counts outstanding single-row statements. Combining `pipelined{}`
with `batch_size{}` or `without_keys` fails at operation selection.

[Bulk lookups](CRUD.md#bulk-lookups) and [bulk updates and erases](CRUD.md#bulk-updates-and-erases)
accept `batch_size` alone or in a singleton set. Lookups preserve input
positions. Updates and erases always return a count.

## Using PostgreSQL

[`postgres::chunked{n}`](STREAMING.md#postgresql-chunked-streaming) is an
execution strategy for `stream` and `for_each_view` only. Use it alone,
in a singleton set, or with [`postgres::active_wait{budget}`](STREAMING.md#active-waiting-between-chunks)
in either order on a connection or a prepared SELECT. The wait policy
requires `chunked`.

For [bulk lookups](CRUD.md#bulk-lookups), `postgres::lateral_lookup{}`
works alone, in a singleton set or with `batch_size` in either order.
It shares the execution strategy category with `pipelined` and `binary_copy`.
Only the PostgreSQL lookup overloads accept it.

[`postgres::key_prefilter{}`](KEY_PREFILTER.md) belongs to the same category
and accepts the same sizing combinations. Only PostgreSQL bulk updates
with built-in integer keys accept this strategy.

[Binary COPY](BINARY_COPY.md) requires exactly `without_keys` and
`postgres::binary_copy{}` in either order. The shared execution strategy
category rejects composition with `postgres::pipelined{}`. One import
is a single command and rejects a row-count sizing modifier.

The [pipelined insert](PIPELINED_INSERTS.md) accepts either a single
`refql::postgres::pipelined` or a set containing that policy. Both use the
same PostgreSQL driver and preserve input order. This example assumes a
caller-owned transaction, events with generated keys and a runtime
`std::size_t width`.

```cpp
auto options = refql::policy_set{refql::postgres::pipelined{width}};
auto keys = refql::insert_many(db, events, options);
```

For repeated batches, pass the same options to
`refql::prepare_insert_many<event>(db, events.size(), options)`.
The plan copies the window size. The options can go out of scope before
execution. The default window is 64. Preparation and non-empty one-shot
calls reject zero before database I/O. Empty one-shot calls still return
an empty key vector.

## Using SQLite

[`refql::sqlite::rowid_keys{}`](ROWID_KEYS.md) uses the same overloads
and accepts a singleton set. It selects a different key retrieval method
for generated-key batches in explicit transactions. The SQLite and PostgreSQL generated-key
policies each require their respective backend.

## Combining values

The [test backend](../tests/crud/dispatch.cpp) accepts an ordered write
and an optional maximum text length. This example uses its types.

```cpp
auto options = memory::ordered{} | memory::max_length{length};
static_assert(decltype(options)::contains<memory::ordered>);
auto maximum = options.get<memory::max_length>().value;

auto keys = refql::insert_many(notes, messages, options);
```

The [common header](../include/refql/policy.hpp) implements `refql::policy`,
`refql::policy_set` and `operator|`. The operator accepts two policies, a
policy and a set in either order, or two sets. The result is a single
non-empty set. Operand order affects the concrete template argument order.
Backend adapters should look up options by type so either order has the
same effect.

A set stores its policy objects by value in a tuple. Composition copies
lvalues and moves rvalues. Pass a move-only policy or set with `std::move`.
A read from an lvalue returns a const reference valid for the lifetime
of that set. A read from a mutable temporary returns the selected value
by move. The set adds no heap allocation of its own. A policy type is
responsible for any resources it stores.

## Extending a backend

Declare a nested `policy_category` type and make the common operator
visible in the policy's namespace. The compiler uses argument-dependent
lookup (ADL) to find the operator when both operands belong to that
namespace.

```cpp
#include <refql/policy.hpp>
#include <cstddef>

namespace example {
using refql::operator|;

struct strategy {};
struct ordered { using policy_category = strategy; };
struct unordered { using policy_category = strategy; };
struct max_length
{
    using policy_category = max_length;
    std::size_t value;
};
}

constexpr auto settings = example::ordered{} | example::max_length{80};
static_assert(settings.get<example::max_length>().value == 80);
```

Use a shared category for alternatives and the policy's own type for a
unique setting. Both direct set construction and composition reject
duplicate categories, including two copies with different runtime values.
For example, `example::ordered{} | example::unordered{}` is ill-formed.

The rules apply at three points.

1. The common set checks category uniqueness at compile time. Construction
   requires no connection or knowledge of backend types.
2. The common operation checks the entity and handles the complete set of
   common grouping options. For backend-specific strategies it looks for
   a matching ADL overload on the connection and the complete policy
   argument. In the backend header, constrain every supported combination. The test adapter
   requires exactly two policies and checks membership of both. Checking
   only for one required member could silently accept an unknown modifier.
3. The backend checks runtime values and session state. Copy the settings
   needed later into the concrete operation. ADL on that handle selects
   execution in the common layer. No policy tuple crosses the compiled
   driver boundary.

See [backend dispatch](BACKENDS.md), the [PostgreSQL adapter](../include/refql/postgres/operations.hpp),
[composition tests](../tests/cpp/policy.cpp) and [regression measurements](POLICY_PERFORMANCE.md).
