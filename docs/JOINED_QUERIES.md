# Named results and dynamic joined queries (M8a.3)

Build the [joins](JOINS.md) first. Both the typed query and its
`.dynamic()` version know the sources, their roles and which occurrences
are nullable. They accept the same projections. Query construction,
field lookup and projection validation perform no database I/O.

## Example

Link `refql::sqlite_mapping`. This query reads the same column from two
roles, chooses a sort field at runtime and returns a complete report.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>
#include <refql/tag.hpp>

#include <iostream>
#include <optional>
#include <string>
#include <string_view>

struct employee
{
    [[=refql::primary_key{}]] int id;
    std::string name;
    [[=refql::foreign_key{^^employee::id}]] std::optional<int> manager_id;
};

struct report
{
    std::string employee_name;
    std::optional<std::string> manager_name;
};

int main()
{
    constexpr auto staff = refql::source<employee, refql::tag<>>;
    constexpr auto manager = refql::source<employee, refql::tag<>>;
    auto query = refql::select(staff)
        .left_join(manager, staff.column<^^employee::manager_id>())
        .dynamic();

    std::optional<int> minimum_id = 1;
    if (minimum_id)
        query.where(staff.column<^^employee::id>() >= *minimum_id);

    std::string_view sort_name = "name";
    auto sort = query.resolve(staff, sort_name);
    if (!sort)
        return 1;
    query.order_by(sort->ascending());

    auto reports = query.project<report>(
        refql::into<^^report::manager_name>(manager.column<^^employee::name>()),
        refql::into<^^report::employee_name>(staff.column<^^employee::name>()));

    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<employee>(*db)
        || !db->execute("INSERT INTO employee VALUES (1,'Ada',NULL),(2,'Bo',1)"))
        return 1;
    auto rows = refql::stream(*db, reports);
    if (!rows)
        return 1;
    for (const auto& row : *rows) {
        if (!row)
            return 1;
        std::cout << row->employee_name << " -> " << row->manager_name.value_or("(none)") << '\n';
    }
}
```

This prints `Ada -> (none)` followed by `Bo -> Ada`. Use
`refql::execute(*db, reports)` for an owning vector of the same reports.

## Named output

`into<^^Output::member>(column)` assigns one selected field to one output
member. The compiler checks the entire mapping when `project<Output>` is
called. Each persisted output member must appear once. Its C++ type must
match the selected column, including the optionality introduced by a
left join. Selecting the same source column twice is an error.

The output record must be default-initializable and its selected members
assignable. Transient members retain their initial values. The decoder
reads by position in the selection and assigns through reflected members.
Output names and declaration order are independent of the SQL column
names and their order. The single-source `project<Output>()` shortcut
still matches by persisted name and is unavailable for joins.

## Runtime fields and filters

| Call | Resolution |
|---|---|
| `query.resolve(manager, "name")` | Check the source token at compile time, then look up its persisted name |
| `query.resolve(1, "name")` | Check the zero-based source index and persisted name at runtime |
| `query.resolve("name")` | Require one matching persisted name in the entire scope |

Here `resolve("name")` fails because both roles have that field. Index zero
is the root. Further indexes follow join order. Names must match exactly.
Unknown, transient, ambiguous and out-of-range selections return an error.
The selector owns a validated index. Its `column()` gives both source and
field indexes, and `nullable()` includes the effect of a left join.

A dynamic query preserves existing typed filters, ordering, limits and
offsets. Additional filters combine with AND. Use the same checked
[comparison and membership operations](DYNAMIC.md) for runtime operands.
For example, after resolving `auto key = query.resolve(manager, "id");`,
check `key` and the result of `key->in({1, 2})` before passing the predicate
to `where`. A statically identified column also accepts `in` directly.
Empty membership is false. To combine multiple roles in one dynamic
Boolean expression, start with a predicate from a resolved field in that
scope. Typed comparisons can also span roles before conversion.

## Runtime projections

The following fragment reuses `query`, `staff`, `manager` and `db` from
the example. Both selectors share the same type, `decltype(query)::field_type`,
so a vector can hold a runtime selection of any width.

```cpp
auto employee_name = query.resolve(staff, "name");
auto manager_name = query.resolve(manager, "name");
if (!employee_name || !manager_name)
    return 1;
auto selection = query.project(*manager_name, *employee_name);
if (!selection)
    return 1;
auto records = refql::execute(*db, *selection);
if (!records)
    return 1;
for (const auto& record : *records) {
    auto boss = record.get(manager.column<^^employee::name>());
    if (!boss)
        return 1;
    std::cout << boss->value_or("(none)") << '\n';
}
```

Both builders accept individual selectors, a braced list or an input
range. Empty and duplicate selections fail before execution. The query
owns the selected coordinates and bound operands. The cursor copies the
decoder when it opens, so the query may then be destroyed.

Each [dynamic row](DYNAMIC_PROJECTIONS.md) owns values in selection order.
Variant alternatives follow source order, then persisted field order within
each source. `selector.index()` identifies the alternative. Two roles with
the same field type keep distinct indexes. `record.get(selector)` returns
a checked variant. `record.get(qualified_column)` returns a checked typed
value, and `get<^^T::member>()` works when the entity occurs once.
An omitted field is a lookup error. A selected NULL is a successful empty
optional. Select a required key to distinguish an absent row from a stored
NULL. Conversion failures propagate through eager reads and cursor steps.

For [grouped joins](DYNAMIC_GROUPING.md), resolve the keys on the joined
input. Group by a parent key and count a required child field to include
parents with zero matches. Counting all rows includes the unmatched row.

See the [SQLite tests](../tests/query/joined_queries.cpp),
[compile-time rejection cases](../tests/query/invalid.cpp) and
[backend contract](BACKENDS.md).
