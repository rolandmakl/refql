#include <refql/query.hpp>
#include <refql/tag.hpp>

#include "../schema/relations.hpp"
#include "../sqlite/check.hpp"

using fixtures::group;
using fixtures::membership;
using refql::sqlite::connection;
using refql::sqlite::read_value;
using test::require;

namespace {

using owner_role = refql::tag<>;
constexpr auto owner = refql::source<group, owner_role>;
constexpr auto sponsor = refql::source<group, refql::tag<>>;
constexpr auto member = refql::source<membership>;
constexpr auto id = member.column<^^membership::id>();
constexpr auto owner_key = member.column<^^membership::owner>();
constexpr auto sponsor_key = member.column<^^membership::sponsor>();
constexpr auto owner_code = owner.column<^^group::code>();
constexpr auto sponsor_code = sponsor.column<^^group::code>();

static_assert(!std::same_as<refql::tag<>, refql::tag<>>);
static_assert(!std::same_as<decltype(owner), decltype(sponsor)>);
static_assert(std::same_as<decltype(owner), decltype(refql::source<group, owner_role>)>);

template<class Query>
auto check_rows(connection& db, const Query& query)
{
    auto rows = require(refql::execute(db, query));
    auto cursor = require(refql::stream(db, query));
    for (const auto& expected : rows)
        CHECK(require(cursor.next()).value() == expected);
    CHECK(!require(cursor.next()));
    return rows;
}

template<class Q>
concept implicit_record = requires(connection& db, Q query) {
    refql::execute(db, query);
};

void forward(connection& db)
{
    constexpr auto joined = refql::select<membership>()
        .inner_join(owner, refql::relationship<^^membership::owner>{})
        .left_join(sponsor, sponsor_key);
    static_assert(!implicit_record<decltype(joined)>);
    using scope = decltype(joined)::scope_type;
    static_assert(scope::size == 3 && !scope::nullable<decltype(owner)>());
    static_assert(scope::nullable<decltype(sponsor)>());
    constexpr auto joins = joined.description.joins;
    static_assert(joins[0].kind == refql::join_kind::inner && joins[1].kind == refql::join_kind::left);
    static_assert(joins[0].foreign_key == refql::column_ref{0, 1});
    static_assert(joins[1].target == refql::column_ref{2, 1});

    auto rank = owner.column<^^group::rank>();
    auto query = joined.where(rank >= 1 && (sponsor_code == "beta" || sponsor_code.is_null()))
        .where(id > 0).order_by(rank.descending(), id.ascending()).limit(3).offset(1)
        .project(id, owner_code, sponsor_code);
    using row = std::tuple<int, std::string, std::optional<std::string>>;
    static_assert(std::same_as<decltype(query)::row_type, row>);
    auto rows = check_rows(db, query);
    auto stmt = require(db.prepare(R"(SELECT m.id, o.code, s.code FROM membership m
        INNER JOIN "group""s" o ON o."group id" = m.owner
        LEFT JOIN "group""s" s ON s.code = m.sponsor
        WHERE o.rank >= ? AND (s.code = ? OR s.code IS NULL) AND m.id > ?
        ORDER BY o.rank DESC, m.id LIMIT ? OFFSET ?)"));
    require(stmt.bind(1, 1));
    require(stmt.bind(2, "beta"));
    require(stmt.bind(3, 0));
    require(stmt.bind(4, 3));
    require(stmt.bind(5, 1));
    std::vector<row> expected;
    while (auto entry = require(stmt.step()))
        expected.emplace_back(require(read_value<int>(*entry, 0)), require(read_value<std::string>(*entry, 1)),
                              require(read_value<std::optional<std::string>>(*entry, 2)));
    CHECK(rows == expected && rows.size() == 2);
    CHECK(!std::get<2>(rows.back()));

    auto scalar = joined.where(sponsor_code != std::nullopt).order_by(id.ascending()).project(sponsor_code);
    static_assert(std::same_as<decltype(scalar)::row_type, std::optional<std::string>>);
    CHECK(check_rows(db, scalar) == std::vector<std::optional<std::string>>({"beta", "alpha"}));
    auto inner = refql::select(member).where(id >= 1).inner_join(sponsor, sponsor_key)
        .order_by(id.ascending()).project(refql::field<^^group::code>);
    static_assert(std::same_as<decltype(inner)::row_type, std::string>);
    CHECK(check_rows(db, inner) == std::vector<std::string>({"beta", "alpha"}));
    CHECK(!refql::execute(db, joined.limit(-1).project(id)));
}

void reverse(connection& db)
{
    auto base = refql::select(owner).left_join(member, owner_key);
    auto query = base.order_by(owner_code.ascending(), id.ascending()).project(owner_code, id, sponsor_key);
    using row = std::tuple<std::string, std::optional<int>, std::optional<std::string>>;
    static_assert(std::same_as<decltype(query)::row_type, row>);
    const std::vector<row> expected{
        {"alpha", 1, "beta"}, {"alpha", 2, {}}, {"beta", 3, "alpha"}, {"beta", 4, {}}, {"gamma", {}, {}}};
    CHECK(check_rows(db, query) == expected);
    auto orphan = base.where(id == std::nullopt).project(owner_code);
    CHECK(check_rows(db, orphan) == std::vector<std::string>{"gamma"});
    auto required = refql::select(owner).inner_join(member, owner_key)
        .order_by(id.ascending()).project(id);
    CHECK(check_rows(db, required) == std::vector<int>({1, 2, 3, 4}));

    constexpr auto another = refql::source<membership, refql::tag<>>;
    auto related = refql::select(member).inner_join(owner, owner_key).inner_join(sponsor, sponsor_key)
        .inner_join(another, another.column<^^membership::owner>(), sponsor)
        .where(id == 1).order_by(another.column<^^membership::id>().ascending())
        .project(another.column<^^membership::id>());
    CHECK(check_rows(db, related) == std::vector<int>({3, 4}));
}

struct employee
{
    [[=refql::primary_key{}]] int id;
    std::string name;
    [[=refql::foreign_key{^^employee::id}]] std::optional<int> manager_id;
};

void self_join(connection& db)
{
    require(refql::create_table<employee>(db));
    require(db.execute("INSERT INTO employee VALUES (1,'Ada',NULL),(2,'Bo',1),(3,'Cy',2)"));
    constexpr auto staff = refql::source<employee, refql::tag<>>;
    constexpr auto manager = refql::source<employee, refql::tag<>>;
    constexpr auto director = refql::source<employee, refql::tag<>>;
    auto name = staff.column<^^employee::name>();
    auto boss = manager.column<^^employee::name>();
    auto base = refql::select(staff).left_join(manager, staff.column<^^employee::manager_id>());
    auto q = base.left_join(director, manager.column<^^employee::manager_id>())
        .order_by(name.ascending()).project(name, boss, director.column<^^employee::name>());
    using row = std::tuple<std::string, std::optional<std::string>, std::optional<std::string>>;
    const std::vector<row> expected{{"Ada", {}, {}}, {"Bo", "Ada", {}}, {"Cy", "Bo", "Ada"}};
    CHECK(check_rows(db, q) == expected);
    auto reverse = refql::select(manager).inner_join(staff, staff.column<^^employee::manager_id>())
        .where(!(name == "Bo" || boss == "Ada")).project(boss);
    CHECK(check_rows(db, reverse) == std::vector<std::string>{"Bo"});
    auto missing = base.where(boss.is_null()).project(boss);
    CHECK(check_rows(db, missing) == std::vector<std::optional<std::string>>{std::nullopt});
}

void decoding_error(connection& db)
{
    require(db.execute(R"(UPDATE "group""s" SET rank = 'invalid' WHERE code = 'beta')"));
    auto query = refql::select(member).left_join(sponsor, sponsor_key)
        .where(id == 1).project(id, sponsor.column<^^group::rank>());
    auto rows = refql::execute(db, query);
    CHECK(!rows && rows.error().message.contains("rank"));
    auto cursor = require(refql::stream(db, query));
    auto row = cursor.next();
    CHECK(!row && row.error().message.contains("rank"));
}

void malformed(connection& db)
{
    auto description = refql::select(member).inner_join(owner, owner_key).description;
    const auto valid = description.joins.front();
    auto rejected = [&](refql::join_term join) {
        auto write = [](refql::sqlite::statement&) -> refql::result<void> { return {}; };
        auto request = description;
        request.joins = {&join, 1};
        auto result = refql::sqlite::open_select(db, {request, write});
        return !result && result.error().code == SQLITE_MISUSE;
    };
    CHECK(rejected(valid)); // Missing projection.
    constexpr std::array fields{refql::projection_term{{1, 0}}};
    description.projection = fields;
    CHECK(!rejected(valid));
    CHECK(rejected({static_cast<refql::join_kind>(100), valid.foreign_key, valid.target}));
    CHECK(rejected({valid.kind, {0, 0}, valid.target}));
    CHECK(rejected({valid.kind, valid.foreign_key, {1, 1}}));
    CHECK(rejected({valid.kind, valid.foreign_key, {0, 0}}));
    CHECK(rejected({valid.kind, valid.foreign_key, {2, 0}}));
    CHECK(rejected({valid.kind, valid.foreign_key, {1, 99}}));
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<group>(db));
    require(refql::create_table<membership>(db));
    require(db.execute(R"(INSERT INTO "group""s" VALUES (1,'alpha',1),(2,'beta',2),(3,'gamma',3))"));
    require(db.execute("INSERT INTO membership VALUES (1,1,'beta'),(2,1,NULL),(3,2,'alpha'),(4,2,NULL)"));
    auto broken = db.execute("INSERT INTO membership VALUES (5,99,NULL)");
    CHECK(!broken && broken.error().extended_code == SQLITE_CONSTRAINT_FOREIGNKEY);
    forward(db);
    reverse(db);
    self_join(db);
    malformed(db);
    decoding_error(db);
}
