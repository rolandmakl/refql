#include <refql/query.hpp>
#include <refql/tag.hpp>
#include "../schema/relations.hpp"
#include "../sqlite/check.hpp"

using refql::into;
using refql::sqlite::connection;
using refql::sqlite::read_value;
using test::require;

namespace {

struct employee
{
    [[=refql::primary_key{}]] int id;
    [[=refql::transient{}]] std::string cache;
    [[=refql::column{"display name"}]] std::string name;
    [[=refql::foreign_key{^^employee::id}]] std::optional<int> manager_id;
};

struct report
{
    std::string employee_name;
    std::optional<std::string> manager_name;
    [[=refql::transient{}]] int scratch = 7;

    bool operator==(const report&) const = default;
};

constexpr auto staff = refql::source<employee, refql::tag<>>;
constexpr auto manager = refql::source<employee, refql::tag<>>;
constexpr auto id = staff.column<^^employee::id>();
constexpr auto name = staff.column<^^employee::name>();
constexpr auto boss = manager.column<^^employee::name>();
constexpr auto boss_id = manager.column<^^employee::id>();
constexpr auto joined = refql::select(staff).left_join(manager, staff.column<^^employee::manager_id>());

auto named(auto query)
{
    return std::move(query).template project<report>(
        into<^^report::manager_name>(boss), into<^^report::employee_name>(name));
}

void explicit_mapping(connection& db)
{
    auto query = named(joined.order_by(id.ascending()));
    static_assert(std::same_as<decltype(query)::row_type, report>);
    auto rows = require(refql::execute(db, query));
    const std::vector<report> expected{{"Ada", {}}, {"Bo", "Ada"}, {"Cy", "Ada"}, {"Di", "Bo"}};
    CHECK(rows == expected);
    auto stream = require(refql::stream(db, named(joined.dynamic().order_by(id.ascending()))));
    for (const auto& wanted : expected)
        CHECK(require(stream.next()).value() == wanted);
    CHECK(!require(stream.next()));
}

void resolution()
{
    auto query = joined.dynamic();
    CHECK(!query.resolve("display name"));
    CHECK(!query.resolve(2, "id"));
    CHECK(!query.resolve(staff, "name"));
    CHECK(!query.resolve(manager, "cache"));
    CHECK(!query.resolve(manager, "id DESC; DROP TABLE employee"));
    CHECK(!query.resolve(staff, "manager.id"));
    auto left = require(query.resolve(staff, "display name"));
    auto right = require(joined.resolve(1, "display name"));
    CHECK(left.name() == right.name() && !left.nullable() && right.nullable());
    CHECK((right.column() == refql::column_ref{1, 1}));
    CHECK(!left.is_null() && right.is_null());
    CHECK(!right.equal(1) && !right.in({1, 2}));
    CHECK(!query.project(left, left));
    CHECK(!query.project({}));
    CHECK(query.project(left, right));
    auto inner = refql::select(staff).inner_join(manager, staff.column<^^employee::manager_id>());
    auto required = require(inner.resolve(manager, "display name"));
    CHECK(!required.nullable() && !required.is_null());
}

auto filtered(bool restrict_managers)
{
    auto base = joined.where(id > 0 && !(boss == "absent" && name == "nobody"))
        .limit(3).offset(0);
    auto query = base.dynamic();
    std::string value = "Ada";
    std::vector<int> ids{1, 2, 3, 4};
    auto manager_name = require(query.resolve(manager, "display name"));
    if (restrict_managers)
        query.where(require(manager_name.equal(std::string_view(value))) || boss_id.is_null());
    query.where(id.in(ids));
    auto key = require(query.resolve(staff, "id"));
    query.order_by(key.descending());
    return query;
}

void predicates(connection& db)
{
    auto base = filtered(true);
    auto rows = require(refql::execute(db, named(base)));
    auto stmt = require(db.prepare(R"(SELECT e."display name", m."display name"
        FROM employee e LEFT JOIN employee m ON m.id = e.manager_id
        WHERE e.id > ? AND NOT (m."display name" = ? AND e."display name" = ?)
        AND (m."display name" = ? OR m.id IS NULL) AND e.id IN (?, ?, ?, ?)
        ORDER BY e.id DESC LIMIT ? OFFSET ?)"));
    require(stmt.bind(1, 0));
    require(stmt.bind(2, "absent"));
    require(stmt.bind(3, "nobody"));
    require(stmt.bind(4, "Ada"));
    for (int i = 1; i <= 4; ++i)
        require(stmt.bind(i + 4, i));
    require(stmt.bind(9, 3));
    require(stmt.bind(10, 0));
    std::vector<report> expected;
    while (auto row = require(stmt.step()))
        expected.push_back({require(read_value<std::string>(*row, 0)),
                            require(read_value<std::optional<std::string>>(*row, 1))});
    CHECK(rows == expected && rows.size() == 3 && !rows.back().manager_name);
    CHECK(require(refql::execute(db, named(filtered(false)))).front().employee_name == "Di");

    auto manager_name = require(joined.resolve(manager, "display name"));
    auto check_ids = [&](auto filter, std::vector<int> expected_ids) {
        auto q = joined.where(std::move(filter)).order_by(id.ascending()).project(id);
        CHECK(require(refql::execute(db, q)) == expected_ids);
    };
    check_ids(require(manager_name.is_null()), {1});
    check_ids(require(manager_name.in({"Bo", "Ada"})), {2, 3, 4});
    check_ids(require(manager_name.in({})), {});
    check_ids(require(manager_name.equal("Ada' OR 1=1 --")), {});
    check_ids(boss_id.in({2, 3}), {4});
    check_ids((name == "Ada") || require(manager_name.equal("Bo")), {1, 4});
    check_ids(require(manager_name.is_not_null()) && boss_id.in({1}), {2, 3});
    auto dynamic = joined.dynamic();
    dynamic.order_by(manager_name.descending(), id.ascending());
    CHECK(require(refql::execute(db, dynamic.project(id))) == std::vector<int>({4, 2, 3, 1}));
    auto ranked = joined.order_by(boss.descending()).dynamic();
    ranked.order_by(id.ascending()).where(id > 0 && (boss_id == 1 || boss_id == 2));
    CHECK(require(refql::execute(db, ranked.project(id))) == std::vector<int>({4, 2, 3}));
}

auto selection()
{
    auto query = filtered(true);
    std::vector<decltype(query)::field_type> fields{
        require(query.resolve(manager, "display name")),
        require(query.resolve(staff, "display name")),
        require(query.resolve(manager, "manager_id"))};
    return require(query.project(fields));
}

void runtime_projection(connection& db)
{
    auto rows = require(refql::execute(db, selection()));
    auto stream = require(refql::stream(db, selection()));
    using row = decltype(selection())::row_type;
    static_assert(std::same_as<decltype(rows[0].get(boss)), refql::result<std::optional<std::string>>>);
    static_assert(std::same_as<row::value_type, std::variant<int, std::string, std::optional<int>,
        std::optional<int>, std::optional<std::string>, std::optional<int>>>);
    auto manager_name = require(joined.resolve(manager, "display name"));
    CHECK(rows.size() == 3);
    CHECK(require(rows.front().get(name)) == "Cy");
    CHECK(require(rows.front().get(boss)) == "Ada");
    CHECK(!require(rows.back().get(boss)));
    CHECK(!rows.front().get(id));
    CHECK(require(rows.front().get(manager_name)) == rows.front().values()[0]);
    for (const auto& expected : rows) {
        auto actual = require(stream.next()).value();
        CHECK(std::ranges::equal(actual.values(), expected.values()));
        CHECK(actual.values()[0].index() == 4 && actual.values()[1].index() == 1);
    }
    CHECK(!require(stream.next()));
}

void decoding_errors(connection& db)
{
    require(db.execute(R"(UPDATE employee SET "display name" = x'00' WHERE id = 1)"));
    auto base = joined.where(id == 2);
    auto check = [&](auto query) {
        auto eager = refql::execute(db, query);
        CHECK(!eager && eager.error().message.contains("display name"));
        auto cursor = require(refql::stream(db, query));
        auto row = cursor.next();
        CHECK(!row && row.error().message.contains("display name"));
    };
    check(named(base));
    check(require(base.dynamic().project(require(base.resolve(manager, "display name")))));
}

void different_sources(connection& db)
{
    using fixtures::membership;
    using fixtures::group;
    require(refql::create_table<group>(db));
    require(refql::create_table<membership>(db));
    require(db.execute(R"(INSERT INTO "group""s" VALUES (1,'beta',3),(2,'alpha',1))"));
    require(db.execute("INSERT INTO membership VALUES (5,1,NULL),(6,2,'beta')"));
    auto groups = refql::source<group>;
    auto query = refql::select<membership>().inner_join(groups, refql::field<^^membership::owner>).dynamic();
    auto rank = require(query.resolve("rank"));
    auto code = require(query.resolve(groups, "code"));
    auto member = require(query.resolve("id"));
    query.where(require(rank.greater(0))).where(refql::field<^^membership::id> > 3);
    query.order_by(code.ascending());
    auto selected = require(query.project(member, code));
    auto rows = require(refql::execute(db, selected));
    CHECK(rows.size() == 2);
    CHECK(require(rows.front().get<^^membership::id>()) == 6);
    CHECK(require(rows.front().get<^^group::code>()) == "alpha");
    CHECK(require(rows.back().get<^^group::code>()) == "beta");
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<employee>(db));
    require(db.execute("INSERT INTO employee VALUES (1,'Ada',NULL),(2,'Bo',1),(3,'Cy',1),(4,'Di',2)"));
    explicit_mapping(db);
    resolution();
    predicates(db);
    runtime_projection(db);
    different_sources(db);
    decoding_errors(db);
}
