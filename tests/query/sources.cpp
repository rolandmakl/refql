#include <refql/query.hpp>
#include "../schema/relations.hpp"
#include "../sqlite/check.hpp"

using fixtures::group;
using fixtures::membership;
using refql::sqlite::connection;
using test::require;

namespace {

using owner_link = refql::relationship<^^membership::owner>;
using sponsor_link = refql::relationship<^^membership::sponsor>;
static_assert(std::same_as<owner_link::source_type, membership>);
static_assert(std::same_as<owner_link::target_type, group>);
static_assert(owner_link::source_member == ^^membership::owner);
static_assert(owner_link::target_member == ^^group::id);
static_assert(owner_link::source_column_index == 1 && owner_link::target_column_index == 0);
static_assert(owner_link::metadata.table == "group\"s" && owner_link::metadata.column == "group id");
static_assert(sponsor_link::target_member == ^^group::code);
static_assert(sponsor_link::metadata.on_update == refql::referential_action::cascade);

struct node
{
    [[=refql::transient{}]] std::string cache;
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^node::id}]] std::optional<int> parent;
};

using parent_link = refql::relationship<^^node::parent>;
static_assert(std::same_as<parent_link::target_type, node>);
static_assert(parent_link::source_column_index == 1 && parent_link::target_column_index == 0);

struct owner_role {};
struct sponsor_role {};
constexpr auto owner = refql::source<group, owner_role>;
constexpr auto sponsor = refql::source<group, sponsor_role>;
constexpr auto id = owner.column<^^group::id>();
constexpr auto code = owner.column<^^group::code>();
constexpr auto rank = owner.column<^^group::rank>();

using scope = decltype(refql::select(owner))::scope_type;
static_assert(scope::size == 1 && scope::contains<decltype(owner)>());
static_assert(!scope::contains<decltype(sponsor)>());
static_assert(scope::index_of<decltype(owner)>() == 0);
static_assert(!scope::nullable<decltype(owner)>());
static_assert(scope::resolve<^^group::rank>() == refql::column_ref{0, 2});
static_assert(scope::sources.front().table.name == "group\"s");
static_assert(std::same_as<decltype(refql::select<group>()), decltype(refql::select(refql::source<group>))>);

// A type-only scope can describe two roles. M8a.1 executes just one source.
using roles = refql::query_scope<refql::source_info<group, owner_role>,
                                 refql::source_info<group, sponsor_role, true>>;
static_assert(roles::index_of<decltype(sponsor)>() == 1);
static_assert(roles::nullable<decltype(sponsor)>());
static_assert(roles::resolve<^^group::code, sponsor_role>() == refql::column_ref{1, 1});
template<class S>
concept unambiguous = requires { S::template resolve<^^group::code>(); };
static_assert(unambiguous<scope> && !unambiguous<roles>);

struct group_label
{
    [[=refql::column{"group id"}]] int number;
    std::string code;
};

void typed(connection& db)
{
    auto base = refql::select(owner);
    static_assert(std::same_as<decltype(base.column<^^group::code>()), decltype(owner.column<^^group::code>())>);
    auto query = base.where(rank >= 1 && !(refql::field<^^group::code> == "other"))
        .order_by(rank.descending(), id.ascending()).limit(2).offset(1);
    constexpr auto shape = decltype(query)::description;
    static_assert(shape.sources.size() == 1);
    static_assert(shape.predicate[0].column == refql::column_ref{0, 2});
    static_assert(shape.predicate[1].column == refql::column_ref{0, 1});
    static_assert(shape.ordering[1].column == refql::column_ref{0, 0});

    auto projected = query.project(code, id);
    static_assert(std::same_as<decltype(projected)::scope_type, scope>);
    static_assert(std::same_as<decltype(projected)::row_type, std::tuple<std::string, int>>);
    auto actual = require(refql::execute(db, projected));
    auto stmt = require(db.prepare(R"(SELECT g.code, g."group id" FROM "group""s" AS g
        WHERE g.rank >= ? AND NOT (g.code = ?) ORDER BY g.rank DESC, g."group id" ASC LIMIT ? OFFSET ?)"));
    require(stmt.bind(1, 1));
    require(stmt.bind(2, "other"));
    require(stmt.bind(3, 2));
    require(stmt.bind(4, 1));
    decltype(actual) expected;
    while (auto row = require(stmt.step()))
        expected.emplace_back(require(row->text(0)), require(row->integer(1)));
    CHECK(actual == expected && actual.size() == 2);
    auto rows = require(refql::stream(db, projected));
    for (const auto& wanted : expected)
        CHECK(require(rows.next()).value() == wanted);
    CHECK(!require(rows.next()));
    auto records = require(refql::execute(db, query.project<group_label>()));
    CHECK(records.front().number == std::get<1>(expected.front()));
    CHECK(require(refql::execute(db, base.where(id == 1))).front().code == "alpha");
}

void dynamic(connection& db)
{
    auto selected = require(refql::dynamic_field<group>::resolve("group id"));
    auto base = refql::select(owner).where(rank >= 1).dynamic();
    base.where(id.in({1, 2, 3})).order_by(selected.descending());
    auto direct = refql::dynamic_select(owner);
    static_assert(std::same_as<decltype(direct), decltype(base)>);
    direct.where(require(selected.in({1, 2, 3})) && rank >= 1).order_by(id.descending());
    auto expected = require(refql::execute(db, base.project(code)));
    CHECK(expected == std::vector<std::string>({"gamma", "beta", "alpha"}));
    CHECK(require(refql::execute(db, direct.project(code))) == expected);
    auto either = (rank > 3) || require(selected.equal(1));
    auto alternatives = refql::select(owner).where(either).order_by(id.ascending());
    CHECK(require(refql::execute(db, alternatives.project(id))) == std::vector<int>({1, 4}));
    auto both = id.in({1, 2}) && require(selected.in({2, 3}));
    CHECK(require(refql::execute(db, refql::select(owner).where(both).project(id))) == std::vector<int>{2});

    auto query = require(base.project(selected));
    auto rows = require(refql::stream(db, query));
    CHECK(require(rows.next()).value().get<^^group::id>().value() == 3);
    auto implicit = refql::select(owner).where(id.in({2, 3}));
    CHECK(require(refql::execute(db, implicit)).size() == 2);
}

void invalid_descriptions(connection& db)
{
    auto description = decltype(refql::select(owner))::description;
    auto write = [](refql::sqlite::statement&) -> refql::result<void> { return {}; };
    auto rejected = [&](refql::select_description request) {
        auto opened = refql::sqlite::open_select(db, {request, write});
        return !opened && opened.error().code == SQLITE_MISUSE;
    };
    auto missing = description;
    missing.sources = {};
    CHECK(rejected(missing));
    auto multiple = description;
    multiple.sources = roles::sources;
    CHECK(rejected(multiple));
    constexpr refql::column_ref foreign{1, 0};
    constexpr std::array fields{refql::projection_term{foreign}};
    auto output = description;
    output.projection = fields;
    CHECK(rejected(output));
    constexpr std::array sorts{refql::sort_term{foreign, refql::sort_direction::ascending}};
    auto sorted = description;
    sorted.ordering = sorts;
    CHECK(rejected(sorted));
    constexpr std::array nodes{refql::expression_node{refql::expression_op::is_null, foreign}};
    auto filtered = description;
    filtered.predicate = nodes;
    CHECK(rejected(filtered));
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<group>(db));
    require(db.execute(R"(INSERT INTO "group""s" VALUES
        (1,'alpha',1), (2,'beta',3), (3,'gamma',2), (4,'other',5))"));
    typed(db);
    dynamic(db);
    invalid_descriptions(db);
}
