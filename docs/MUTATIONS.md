# Filtered updates and erases

Use `<refql/query.hpp>` and the backend header. A mutation applies one
change to every matching row in a single table. Choose
[`update_many`](CRUD.md#bulk-updates-and-erases) when different keys need
different values. A filtered change works even on a keyless record.

## Typed expressions

```cpp
struct task
{
    [[=refql::primary_key{}]] int id;
    std::string status;
    std::optional<int> priority;
};

constexpr auto id = refql::field<^^task::id>;
constexpr auto status = refql::field<^^task::status>;
constexpr auto priority = refql::field<^^task::priority>;

auto finish = refql::update<task>()
    .set(status, "done")
    .set(priority, std::nullopt)
    .where((priority > 5 || priority.is_null()) && status == "open");
auto updated = refql::execute(db, finish);

auto remove = refql::erase<task>().where(status == "done").where(id < 100);
auto erased = refql::execute(db, remove);
```

By default `execute` returns `result<std::int64_t>` with the direct affected row
count, including zero. The caller controls transactions. Construction
performs no I/O. Builders own their values, including text supplied as
literals or string views. The backend binds assignments in `set` order,
then predicate operands in expression order, even when `where` came first.

Typed builders return a new value at each step. The compiler checks
field ownership, operand compatibility and duplicate assignments.
Only persisted, non-key, non-generated fields can be assigned. Use
`std::nullopt` or an empty optional to clear a nullable member. A value
or an engaged optional writes its contents. Both builders accept
[computed assignments and RETURNING](RELATIONAL_QUERIES.md#computed-writes).
For example, `.set(priority, refql::coalesce(priority, 0) + 1)` increments
a missing priority to one. RETURNING operands bind after the predicate.
Prepared operations check input and output expressions on reuse.
Joins, grouping, ordering and pagination are outside this API.

**Choose either a predicate or `all_rows()`.** An update also needs at
least one assignment. Incomplete typed expressions cannot execute or be
prepared. For example, an intentional table-wide update can use
`refql::update<task>().set(priority, 0).all_rows()`. The guard catches
missing filters. It cannot prove selectivity. As in [SELECT](DYNAMIC.md),
successive `where` clauses combine with AND, an empty `in` is false and
its negation matches every row.

## Runtime selection

A named dynamic builder changes in place. Start with `dynamic_update<T>()`
or `dynamic_erase<T>()`, call `.dynamic()` on a typed chain, or pass a
runtime predicate such as `id.in(ids)` to a typed `where`.

```cpp
refql::result<std::int64_t> edit(auto& db, std::string_view target,
                                 std::string_view filter, int key,
                                 bool only_open)
{
    auto q = refql::dynamic_update<task>();
    if (auto set = q.set(target, "done"); !set)
        return refql::unexpected(set.error());
    auto field = q.resolve(filter);
    if (!field)
        return refql::unexpected(field.error());
    auto match = field->equal(key);
    if (!match)
        return refql::unexpected(match.error());
    q.where(std::move(*match));
    if (only_open)
        q.where(status == "open");
    return refql::execute(db, q);
}

auto q = refql::dynamic_erase<task>();
q.where(id.in({3, 5})).where(status == "done");
auto count = refql::execute(db, q);
```

`resolve` accepts exact persisted column names. A typed builder also
offers `resolve`. Check resolution and predicate errors before appending
a condition. They are separate operations and do not modify the query.

On a dynamic update, `set(typed_field, value)` remains compile-time
checked and chainable. `set(name, value)` and `set(resolved_field, value)`
on a named builder return `result<void>`. Invalid runtime assignments
leave the builder in an error state so an ignored failure cannot silently
write a subset of the fields. Start a fresh builder after an assignment
error. Preparation and execution check duplicate targets, missing
assignments and the choice between `where` and `all_rows`.

## Reusing a statement

```cpp
auto change = [](int key, std::string_view value) {
    return refql::update<task>().set(status, value).where(id == key);
};
auto plan = refql::prepare_update(db, change(1, "open"));
if (plan) {
    auto result = plan->execute(change(2, "done"));
}
```

`prepare_erase(db, query)` works the same way. The move-only handle
retains the backend session. Use it serially. Preparation records the shape
without retaining the example values or executing the change. Supply a
query of the same type at execution. Dynamic shapes must also match the
assignment order and predicate structure, including field choices,
operators and `in` lengths. A mismatch fails before execution and the
plan can be used again. After database errors follow the usual
[transaction recovery rules](ERRORS.md).

See the [shared tests](../tests/shared/mutation.hpp) and
[performance comparison](LOOKUP_AND_MUTATION_PERFORMANCE.md).
