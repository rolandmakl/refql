# Query tour

The entity below opts into a generated key.

```cpp
struct [[=refql::table{"users"}]] User
{
    [[=refql::primary_key{.generated = true}]]
    std::int64_t id{};

    [[=refql::unique{}]]
    std::string username;

    std::string name;
    std::optional<int> age;
    std::chrono::sys_seconds created_at;
};
```

The excerpts below show individual operations. They assume an open SQLite connection called `database`. See the [executable examples](../examples/README.md) for complete programs on both backends.

## 1. Explicit SQL and RAII resources

```cpp
auto stmt = database.prepare("SELECT name FROM users WHERE id = ?");
// Bind parameters and step through results explicitly.
```

## 2. Reflected object mapping and CRUD

```cpp
// With an open connection and an existing users table
User user{.username = "ada", .name = "Ada"};
auto id = refql::insert(database, user);
if (id) {
    auto found = refql::find<User>(database, *id);
    // Check found for errors and *found for a matching record.
}
```

## 3. Optional type-safe query construction

```cpp
using refql::field;
int minimum_age = 18; // May come from runtime input.

auto query = refql::select<User>()
    .where(field<^^User::age> >= minimum_age &&
           field<^^User::name> != "John")
    .order_by(field<^^User::created_at>.descending())
    .limit(10);

auto users = refql::execute(database, query);
```

The compiler checks field ownership and operand compatibility. The query owns
its operands. SQLite binds the values during execution and returns a
`refql::result<std::vector<User>>`. See the [complete example](QUERY.md).

### Dynamic composition and runtime fields

Use a dynamic builder when the set of clauses depends on user input.
Named builders update in place. The compiler still checks typed fields.

```cpp
auto query = refql::dynamic_select<User>();
if (minimum_age_filter)
    query.where(refql::field<^^User::age> >= *minimum_age_filter);
if (selected_names)
    query.where(refql::field<^^User::name>.in(*selected_names));

auto sort = refql::dynamic_field<User>::resolve(sort_by);
if (!sort)
    return refql::unexpected(sort.error());
query.order_by(sort->descending());
auto users = refql::execute(database, query);
```

Lookups use exact persisted column names. Repeated filters combine with AND.
An empty list matches no rows. Call `.dynamic()` on a typed query to keep
its existing filters, sorting and pagination. Both builders use the same
backend operation and return complete records by default. See the [working example
and runtime comparison API](DYNAMIC.md).

### Typed projections

Both builders accept a [typed projection](PROJECTIONS.md) as the final
step. Reuse a base query to select a single value, a tuple or a named record.

```cpp
struct UserSummary
{
    std::string username;
    std::optional<int> age;
};

auto base = refql::select<User>().order_by(refql::field<^^User::id>.ascending());
auto names = base.project(refql::field<^^User::username>);
auto pairs = base.project(refql::field<^^User::username>, refql::field<^^User::age>);
auto summaries = refql::execute(database, base.project<UserSummary>());
```

The last line returns `refql::result<std::vector<UserSummary>>`. SQLite
selects only `username` and `age`. Reflection verifies the persisted names
and exact types of the output members, including optionality.

### Calculated output

Both builders can calculate a display name and a nullable age in the
database. A checked runtime name can replace a reflected field in a calculation.

```cpp
auto q = refql::dynamic_select<User>();
auto column = q.resolve_as<std::string>("name");
if (!column)
    return refql::unexpected(column.error());
auto display = refql::upper(refql::trim(*column));
auto rows = refql::execute(database, q.order_by(display.ascending())
    .project(display, refql::field<^^User::age> + 1));
```

The result contains a string and an optional integer per row. An absent
age stays absent. See the [executable example](../examples/expressions/main.cpp)
and [execution modes](RELATIONAL_QUERIES.md#running-computed-queries).

### Runtime-selected projections

When the caller chooses columns, resolve each persisted name first. Either
builder accepts individual selectors or a range of them.

```cpp
auto column = refql::dynamic_field<User>::resolve(requested_name);
if (!column)
    return refql::unexpected(column.error());
auto query = refql::select<User>().project(*column);
if (!query)
    return refql::unexpected(query.error());
auto rows = refql::execute(database, *query);
```

Even a single runtime field produces a `dynamic_row<User>`. Read a field
by its typed member or its selector, or iterate the selected values in
request order. See [runtime-selected projections](DYNAMIC_PROJECTIONS.md)
for a working example and the distinction between an omitted field and NULL.

### Lazy result sets

Pass any of the queries above to `stream` to read rows one at a time.
Check opening and iteration separately.

```cpp
auto rows = refql::stream(database, refql::select<User>()
    .order_by(refql::field<^^User::id>.ascending())
    .project(refql::field<^^User::username>));
if (!rows)
    return refql::unexpected(rows.error());

for (const auto& username : *rows) {
    if (!username)
        return refql::unexpected(username.error());
    process(*username);
}
```

The move-only result set is a single-pass C++20 input range. Use
`rows->next()` for explicit stepping and `rows->close()` to release a
cursor early and check cleanup. See [streaming](STREAMING.md) for
ownership, invalidation and error handling.

### Qualified sources

A role type identifies one occurrence of an entity. Include `<refql/tag.hpp>`
for inline roles. Both builders accept a source token.
A qualified column keeps that role through filters, ordering,
projection and conversion to a dynamic builder.

```cpp
constexpr auto account = refql::source<User, refql::tag<>>;
auto id = account.column<^^User::id>();
auto username = account.column<^^User::username>();
auto query = refql::select(account).where(id > 0).project(username);
auto names = refql::execute(database, query);
```

[Relationship descriptors and query scopes](SOURCES.md) expose the
endpoints of existing foreign keys and check source identity at compile
time. Each use of `tag<>` supplies a fresh role. Keep the token to reuse it.

### Foreign-key joins

For an employee whose optional `manager_id` references `Employee::id`,
a self-join can return every employee and their manager's name.

```cpp
constexpr auto staff = refql::source<Employee, refql::tag<>>;
constexpr auto manager = refql::source<Employee, refql::tag<>>;
auto query = refql::select(staff)
    .left_join(manager, staff.column<^^Employee::manager_id>())
    .project(staff.column<^^Employee::name>(), manager.column<^^Employee::name>());
auto rows = refql::execute(database, query);
```

With a required string name, the result row is
`std::tuple<std::string, std::optional<std::string>>`. See the
[complete example](JOINS.md) for reverse joins, NULL tests and
typed projection rules.

### Named joined results

Match fields explicitly when both sources expose a column called `name`.
The compiler checks that every persisted result member receives a value
of its exact type, including the manager's optional name.

```cpp
struct Report {
    std::string employee_name;
    std::optional<std::string> manager_name;
};

auto base = refql::select(staff)
    .left_join(manager, staff.column<^^Employee::manager_id>())
    .dynamic();
auto reports = base.project<Report>(
    refql::into<^^Report::employee_name>(staff.column<^^Employee::name>()),
    refql::into<^^Report::manager_name>(manager.column<^^Employee::name>()));
auto results = refql::stream(database, reports);
```

Use `base.resolve(manager, "name")` for a checked runtime field.
See [joined queries](JOINED_QUERIES.md) for conditional filters,
runtime ordering and projections.

### Aggregate projections

Count all users, count users with a known age and compute their mean age
in one query.

```cpp
auto age = refql::field<^^User::age>;
auto summary = refql::select<User>()
    .project(refql::count(), refql::count(age), refql::avg(age));
auto rows = refql::execute(database, summary);
```

The result contains one tuple with two `std::int64_t` counts and an
`std::optional<double>` mean. If the table is empty, both counts are zero
and the mean is empty. See [aggregate projections](AGGREGATES.md)
for extrema, sums, named results, NULLs and overflow.

To list ages shared by at least two users, group by the optional age and
filter the counts. Users with an unknown age form one group.

```cpp
auto age = refql::field<^^User::age>;
auto by_age = refql::select<User>()
    .group_by(age)
    .having(refql::count() >= 2)
    .order_by(refql::count().descending(), age.ascending())
    .project(age, refql::count());
auto groups = refql::execute(database, by_age);
```

The [grouped query](GROUPING.md) returns one tuple per qualifying
age. Every bare field in the projection, HAVING and ordering must be a key.

When the field name comes from the caller, resolve it against the input
query. For example, `column_name` could be `"age"` or `"name"`.

```cpp
auto input = refql::select<User>();
if (auto key = input.resolve(column_name)) {
    if (auto groups = input.group_by(*key)) {
        auto query = groups->order_by(key->ascending())
            .project(refql::group_keys, refql::count());
        auto rows = refql::execute(database, query);
    }
}
```

Each result contains a dynamic key row and a signed 64-bit count.
The [runtime grouping example](DYNAMIC_GROUPING.md) also shows
how to count children while keeping parents with no matches.
