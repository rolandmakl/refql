# Composite keys and relationships

A membership belongs to a team and a user. A user can join several
teams, and each team can have several members. The pair identifies a
single membership.

```cpp
#include <refql/crud.hpp>
#include <refql/query.hpp>

struct [[=refql::composite_primary_key{"team_id", "user_id"},
         =refql::composite_unique{"team_id", "alias"}]] membership
{
    std::string user_id;
    [[=refql::column{"team_id"}]] int team;
    std::optional<std::string> alias;
    int level;
};
```

Type-level annotations use persisted names because the fields have
yet to be declared. The example deliberately declares the members in
a different order from the key. Each group must contain at least two
distinct persisted fields. A table can have one primary key and several
unique constraints. Every primary component is supplied and non-null.
For a generated scalar ID plus a unique pair, use the existing generated
`primary_key` member annotation alongside `composite_unique`.

## CRUD

```cpp
membership row{"amy", 42, "a", 3};
auto key = refql::make_key<membership>(42, "amy");
auto stored = refql::insert(db, row);
auto found = refql::find<membership>(db, key);
auto same_key = refql::key_of(row);
```

`key_type_t<membership>` is an owning `composite_key<membership>`.
Its constructor checks the argument count and rejects narrowing.
The template argument distinguishes keys of unrelated records even
when they use identical member types. `key.get<0>()` and `key.get<1>()`
borrow the team and user values. Scalar keys keep their original type.

INSERT decodes the returned key in annotation order. UPDATE binds
non-key fields in persisted order, followed by every key component.
Both mutation builders reject assignments to any primary component.
A key-only table supports insert, lookup and erase.

Use the same keys in [prepared and bulk CRUD](CRUD.md). Ordered lookups
preserve duplicates and misses. Updates and erases reject duplicate
complete keys before writing. Backend parameter limits count every
component. The caller controls the transaction across groups.
[Keyset pages](KEYSET.md) append missing key fields in annotation order.

## Upsert

```cpp
constexpr auto team = refql::field<^^membership::team>;
constexpr auto alias = refql::field<^^membership::alias>;
constexpr auto user = refql::field<^^membership::user_id>;

auto by_id = refql::upsert(row);
auto by_alias = refql::upsert(row, team, alias).returning(user);
auto runtime = refql::dynamic_upsert(row, std::array{"team_id", "alias"});
if (runtime) {
    auto ignored = refql::execute(db, runtime->do_nothing().returning(user));
}
```

Specify the complete primary or unique group in declaration order.
A runtime range may contain persisted names or resolved fields. Both
paths exclude primary and conflict columns from assignments. A skipped
insert returns no rows. Multiple NULL aliases are allowed within a team.
A component qualifies as a scalar target only if it has an independent
scalar constraint.

## Joins

```cpp
struct [[=refql::composite_foreign_key{
    refql::link{"team", ^^membership::team},
    refql::link{"member", ^^membership::user_id}}
    .on_delete(refql::referential_action::cascade)]] permission
{
    [[=refql::primary_key{}]] int id;
    int team;
    std::string member;
};

constexpr auto fk = refql::relationship_of<^^permission::team, ^^permission::member>;
constexpr auto parent = refql::source<membership>;
constexpr auto child = refql::source<permission>;
constexpr auto id = refql::field<^^permission::id>;
auto grants = refql::select(child).inner_join(parent, fk).project(id, alias);
auto including_empty = refql::select(parent).left_join(child, fk).project(user, id);
```

Each link pairs a local SQL name with a reflected target member. The
target must be one complete primary or unique group on one table.
Types must agree after removing optional wrappers. Both `.on_delete()`
and `.on_update()` default to NO ACTION. SET NULL requires all local
components to be optional. SET DEFAULT also accepts required components
with explicit [database defaults](DEFAULTS.md). With ordinary SQL foreign-key
semantics, a NULL in any component bypasses the match. Applications
requiring all-or-none values must enforce that additional rule.

Use `composite_references` with the same links for a logical relationship
such as one on a SQL view. It creates no database constraint. For a
role-qualified child, use
`child.relationship<^^permission::team, ^^permission::member>()`.
For self-joins, qualify the fields of both roles in explicit comparisons.

```cpp
constexpr auto local_team = refql::field<^^permission::team>;
constexpr auto local_user = refql::field<^^permission::member>;
auto typed = refql::select(child).left_join(parent,
    local_team == team && local_user == user);
auto dynamic = refql::dynamic_select<permission>().left_join(parent, std::array{
    refql::join_condition{"team", "team_id"},
    refql::join_condition{"member", "user_id"}});
```

Both builders accept relationship tokens and typed conjunctions.
Runtime comparisons use a nonempty range of name pairs with optional
comparison operators, or pairs of resolved fields for equality.
All comparisons stay in ON, preserving unmatched rows of a left join.
Prepared queries check the full sequence. See the [integration tests](../tests/shared/composite.hpp)
and [lookup measurements](BENCHMARKS.md#m18-composite-lookups).
