#ifndef REFQL_TEST_RELATIONS_H
#define REFQL_TEST_RELATIONS_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace relations {

struct [[=refql::table{"M12 departments"}]] department
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

struct [[=refql::table{"M12 employee's \"table\""}]] employee
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^department::id, refql::referential_action::cascade}]]
    [[=refql::column{"dept id"}]] [[=refql::indexed{}]] int dept;
};

struct [[=refql::table{"M12 generated"}]] automatic
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

struct [[=refql::table{"M12 logical"}]] logical
{
    [[=refql::references{^^department::id}]] int dept;
};

struct [[=refql::sql_view{"M12 \"summary\""}]] summary
{
    [[=refql::references{^^department::id}]] int dept;
    [[=refql::column{"count total"}]] std::int64_t total;
    bool operator==(const summary&) const = default;
};

struct [[=refql::sql_view{"M12 names"}]] names { std::string name; };
struct [[=refql::sql_view{"M12 joined"}]] joined { std::string name; std::int64_t count; };
struct [[=refql::sql_view{"M12 average"}]] average { std::optional<double> mean; };
struct [[=refql::sql_view{"M12 departments"}]] wrong_kind { int id; };
struct [[=refql::sql_view{"M12 names"}]] wrong_type { int name; };
struct [[=refql::sql_view{"M12 names"}]] wrong_column { int missing; };
struct [[=refql::sql_view{"M12 \"summary\""}]] subset { int dept; };

void savepoints(auto& db)
{
    using test::require;
    auto tx = require(db.begin_transaction());
    auto p = require(tx.make_savepoint());
    static_assert(!std::copy_constructible<decltype(p)>);
    auto outer = std::move(p);
    CHECK(!p.active() && !p.commit() && !p.rollback());
    require(refql::create_table<department>(db));
    auto inner = require(tx.make_savepoint());
    CHECK(!tx.commit() && !outer.commit());
    require(refql::insert(db, department{1, "A"}));
    require(inner.commit());
    CHECK(!inner.active() && !inner.commit());
    CHECK(require(refql::list<department>(db)).size() == 1);
    auto child = require(tx.make_savepoint());
    require(outer.rollback());
    CHECK(!child.active() && !child.rollback() && outer.active());
    CHECK(!require(refql::table_exists<department>(db)));
    require(refql::create_table<department>(db));
    require(outer.rollback());
    require(outer.commit());
    require(refql::create_table<department>(db));
    {
        auto abandoned = require(tx.make_savepoint());
        require(refql::insert(db, department{1, "A"}));
        CHECK(!refql::insert(db, department{1, "B"}));
    }
    CHECK(require(refql::list<department>(db)).empty());
    auto accepted = require(tx.make_savepoint());
    require(refql::insert(db, department{1, "A"}));
    require(accepted.commit());
    auto expired = require(tx.make_savepoint());
    require(tx.rollback());
    CHECK(!expired.active() && !expired.rollback() && !tx.make_savepoint());
    CHECK(!require(refql::table_exists<department>(db)));
}

void inspect(auto& db)
{
    using test::require;
    CHECK(require(refql::table_exists<employee>(db)));
    CHECK(!require(refql::view_exists<employee>(db)));
    CHECK(require(refql::table_exists(db, refql::sql_name_of(^^employee))));
    CHECK(!require(refql::table_exists(db, "' OR 1=1 --")));
    CHECK(!refql::inspect_columns(db, "missing") && !refql::inspect_indexes(db, "missing"));
    CHECK(!refql::inspect_foreign_keys(db, "missing") && !refql::inspect_primary_key(db, "missing"));
    CHECK(!refql::view_exists(db, std::string_view("a\0b", 3)));
    CHECK(std::ranges::contains(require(refql::list_tables(db)), refql::sql_name_of<employee>()));
    require(refql::create_table<automatic>(db));
    auto generated = require(refql::inspect_columns<automatic>(db));
    CHECK(generated[0].generated && generated[0].nullable == false);
    auto cols = require(refql::inspect_columns<employee>(db));
    CHECK(cols.size() == 2 && cols[0].primary_key_position == 1);
    CHECK(cols[1].position == 2 && cols[1].name == "dept id" && cols[1].nullable == false);
    CHECK(cols[1].declared_type && !cols[1].default_expression);
    CHECK(require(refql::inspect_primary_key<employee>(db)) == std::vector<std::string>{"id"});
    auto indexes = require(refql::inspect_indexes<employee>(db));
    CHECK(std::ranges::any_of(indexes, [](const auto& idx) {
        return !idx.unique && idx.terms.size() == 1 && idx.terms[0].column == "dept id";
    }));
    auto refs = require(refql::inspect_foreign_keys<employee>(db));
    CHECK(refs.size() == 1 && refs[0].columns[0] == "dept id" && refs[0].target_columns[0] == "id");
    CHECK(refs[0].target_table == "M12 departments" && refs[0].on_delete == refql::referential_action::cascade);
    CHECK(require(refql::inspect_foreign_keys<logical>(db)).empty());
    CHECK(require(refql::validate_table<logical>(db)).valid());

    require(db.execute("CREATE TABLE m12_parent(a int, b int, PRIMARY KEY(b,a))"));
    require(db.execute("CREATE TABLE m12_child(x int DEFAULT 7, y int, FOREIGN KEY(y,x) REFERENCES m12_parent(b,a))"));
    require(db.execute("CREATE INDEX m12_pair ON m12_child(y DESC,x ASC)"));
    CHECK((require(refql::inspect_primary_key(db, "m12_parent")) == std::vector<std::string>{"b", "a"}));
    auto child = require(refql::inspect_columns(db, "m12_child"));
    CHECK(child[0].default_expression && child[0].nullable == true);
    auto fk = require(refql::inspect_foreign_keys(db, "m12_child"));
    CHECK(fk.size() == 1 && fk[0].columns[0] == "y" && fk[0].target_columns[1] == "a");
    auto pair = require(refql::inspect_indexes(db, "m12_child"));
    CHECK(pair.size() == 1 && pair[0].terms.size() == 2);
    CHECK(pair[0].terms[0].column == "y" && pair[0].terms[0].order == refql::index_order::descending);
    CHECK(pair[0].terms[1].order == refql::index_order::ascending);
}

void run(auto& db, bool checked_aggregates)
{
    using test::require;
    savepoints(db);
    auto tx = require(db.begin_transaction());
    require(refql::create_table<department>(db));
    require(refql::create_table<employee>(db));
    require(refql::create_table<logical>(db));
    inspect(db);
    require(refql::insert(db, department{1, "Engineering"}));
    require(refql::insert(db, employee{1, 1}));
    require(refql::insert(db, employee{2, 1}));

    constexpr auto dept = refql::field<^^employee::dept>;
    constexpr auto id = refql::field<^^department::id>;
    constexpr auto name = refql::field<^^department::name>;
    constexpr auto total = refql::field<^^summary::total>;
    constexpr auto key = refql::field<^^summary::dept>;
    CHECK(!require(refql::validate_view<wrong_kind>(db)).valid());
    CHECK(!require(refql::validate_view<names>(db)).valid());
    CHECK(!refql::create_view(db, refql::select<department>().where(id == 1).project<names>()));
    CHECK(!refql::create_view(db, refql::select<department>().limit(1).project<names>()));
    CHECK(!require(refql::view_exists<names>(db)));
    require(refql::create_view(db, refql::select<department>().dynamic().project<names>()));
    CHECK(require(refql::validate_view<names>(db)).valid());
    CHECK(!require(refql::validate_view<wrong_type>(db)).valid());
    CHECK(!require(refql::validate_view<wrong_column>(db)).valid());
    auto definition = refql::select<employee>().group_by(dept).project<summary>(
        refql::into<^^summary::total>(refql::count()), refql::into<^^summary::dept>(dept));
    require(refql::create_view(db, definition));
    CHECK(require(refql::view_exists<summary>(db)) && !require(refql::table_exists<summary>(db)));
    CHECK(std::ranges::contains(require(refql::list_views(db)), refql::sql_name_of<summary>()));
    CHECK((require(refql::validate_schema<employee, summary>(db)).valid()));
    CHECK(!require(refql::validate_view<subset>(db)).valid());
    CHECK(require(refql::validate_view<subset>(db, refql::validation_mode::compatible)).valid());
    auto columns = require(refql::inspect_columns<summary>(db));
    CHECK(columns.size() == 2 && columns[0].name == "count total" && !columns[0].nullable);
    CHECK(require(refql::inspect_primary_key<summary>(db)).empty());
    CHECK(require(refql::inspect_foreign_keys<summary>(db)).empty());
    auto q = refql::select<summary>().where(total > 1);
    auto expected = require(refql::execute(db, definition));
    CHECK((expected == std::vector<summary>{{1, 2}}));
    CHECK(require(refql::execute(db, q)) == expected);
    auto prepared = require(refql::prepare_select(db, q));
    CHECK(require(prepared.execute(q)) == expected);
    auto rows = require(refql::stream(db, q.dynamic()));
    CHECK(require(rows.next()) == expected.front());
    require(rows.close());
    auto join = refql::select<summary>().inner_join(refql::source<department>, key);
    require(refql::create_view(db, join.project<joined>(
        refql::into<^^joined::name>(name), refql::into<^^joined::count>(total))));
    int seen = 0;
    require(refql::for_each_view(db, refql::select<joined>(), [&](const auto& row) {
        CHECK(row.name == "Engineering" && row.count == 2);
        ++seen;
    }));
    CHECK(seen == 1);
    require(db.execute("CREATE VIEW m12_external AS SELECT id FROM \"M12 departments\""));
    struct [[=refql::sql_view{"m12_external"}]] external { int id; };
    CHECK(require(refql::validate_view<external>(db)).valid());
    CHECK(require(refql::execute(db, refql::select<external>())).front().id == 1);
    auto mean = refql::select<employee>().project<average>(
        refql::into<^^average::mean>(refql::avg(dept)));
    CHECK(refql::create_view(db, mean).has_value() == checked_aggregates);
    CHECK(require(refql::view_exists<average>(db)) == checked_aggregates);
    if (checked_aggregates)
        CHECK(require(refql::execute(db, refql::select<average>())).front().mean == 1.0);
    require(tx.rollback());
}

} // namespace relations

#endif // REFQL_TEST_RELATIONS_H
