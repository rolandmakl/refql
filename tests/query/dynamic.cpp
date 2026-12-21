#include <refql/query.hpp>
#include "../../src/sql/select.hpp"
#include "../sqlite/check.hpp"

#include <limits>
#include <memory>
#include <sstream>

using test::require;
using refql::field;
using refql::sqlite::connection;

namespace {

struct [[=refql::table{"group"}]] player
{
    [[=refql::transient{}]] std::string_view cache = "fresh";
    std::optional<int> score;
    [[=refql::column{"display\"name"}]] std::string name;
    std::string team;
    bool active;
    bool operator==(const player&) const = default;
};

using selector = refql::dynamic_field<player>;
constexpr auto score = field<^^player::score>;
constexpr auto name = field<^^player::name>;
constexpr auto team = field<^^player::team>;
constexpr auto active = field<^^player::active>;

struct ambiguous
{
    int id;
    [[=refql::column{"id"}]] int other;
};

struct resource { std::unique_ptr<int> value; };

template<class R>
concept accepts_resources = requires(R&& values) {
    field<^^resource::value>.in(std::forward<R>(values));
};
static_assert(accepts_resources<std::vector<std::unique_ptr<int>>>);
static_assert(!accepts_resources<std::vector<std::unique_ptr<int>>&>);
static_assert(!accepts_resources<std::span<std::unique_ptr<int>>>);

void owned_ranges()
{
    const std::string original(128, 'x');
    std::vector<std::string> input{original};
    auto copy = name.in(std::span{input});
    CHECK(input.front() == original);
    input.clear();
    auto verify_copy = [&](auto, const auto& value) {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(value)>, std::string>)
            CHECK(value == original);
    };
    copy.visit(verify_copy);

    std::vector<std::unique_ptr<int>> owners;
    owners.push_back(std::make_unique<int>(42));
    auto moved = field<^^resource::value>.in(std::move(owners));
    int actual = 0;
    auto verify = [&](auto, const auto& value) { actual = *value; };
    moved.visit(verify);
    CHECK(actual == 42);
}

void rendering()
{
    auto render = [](const auto& query, std::size_t& slot) {
        refql::sql::builder sql(64);
        refql::sql::append_predicate(sql, query.description().predicate, slot, '$',
            [&](auto) { sql.append("x"); });
        return std::move(sql).finish();
    };
    auto query = refql::dynamic_select<player>();
    query.where(!(score.in({1, 2}) || (active == true && score.is_null())));
    query.where(name.in({}));
    std::size_t slot = 0;
    CHECK(render(query, slot) == "((NOT (x IN ($1, $2) OR (x = $3 AND x IS NULL))) AND (1 = 0))");
    CHECK(slot == 3);

    auto deep = refql::dynamic_select<player>();
    for (int i = 0; i < 4096; ++i)
        deep.where(score > i);
    slot = 0;
    auto sql = render(deep, slot);
    CHECK(slot == 4096 && sql.starts_with(std::string(4095, '(')) && sql.ends_with(" AND x > $4096)"));
}

void resolution()
{
    for (auto invalid : {"", "cache", "name", "unknown", "TEAM", "player.team",
                         "score DESC", "score; DROP TABLE users; --"})
        CHECK(!selector::resolve(invalid));
    CHECK(!refql::dynamic_field<ambiguous>::resolve("id"));

    auto points = require(selector::resolve("score"));
    auto alias = require(selector::resolve(std::string("display\"name")));
    CHECK(points.index() == 0 && points.nullable());
    CHECK(alias.index() == 1 && alias.name() == "display\"name" && !alias.nullable());
    CHECK(!alias.is_null() && !alias.is_not_null());
    CHECK(!points.greater_equal("3") && !points.equal(3.2));
    CHECK(!alias.equal(33) && !alias.less(42));
    CHECK(!points.in(std::vector<std::string>{}));
    CHECK(!points.in(std::initializer_list<std::string_view>{}));
    CHECK(!points.in(std::vector<std::optional<int>>{2, std::nullopt}));
    CHECK(!require(selector::resolve("active")).equal(1));
}

auto filtered(std::optional<int> minimum, std::optional<std::string> group)
{
    auto query = refql::dynamic_select<player>();
    if (minimum)
        query.where(score >= *minimum);
    if (group)
        query.where(team == std::string_view(*group));
    return query;
}

void optional_filters(connection& db)
{
    const auto all = filtered({}, {});
    auto qualified = filtered(10, {});
    static_assert(std::same_as<decltype(qualified), refql::dynamic_select_query<player>>);
    CHECK(require(refql::execute(db, all)).size() == 5);
    CHECK(require(refql::execute(db, qualified)).size() == 3);
    CHECK(require(refql::execute(db, filtered(10, "Blue"))).size() == 2);
    CHECK(require(refql::execute(db, filtered({}, "Green"))).empty());
    auto copy = qualified;
    copy.where(team == "Red");
    CHECK(require(refql::execute(db, copy)).size() == 1);
    CHECK(require(refql::execute(db, qualified)).size() == 3);
    CHECK(!refql::execute(db, qualified.limit(-1)));
    CHECK(!refql::execute(db, qualified.limit(2).offset(std::numeric_limits<std::uint64_t>::max())));
    CHECK(require(refql::execute(db, qualified.offset(0))).size() == 2);
}

void comparisons(connection& db)
{
    auto points = require(selector::resolve("score"));
    auto count = [&](auto filter) {
        auto q = refql::dynamic_select<player>().where(require(std::move(filter)));
        return require(refql::execute(db, q)).size();
    };
    CHECK(count(points.is_null()) == 1 && count(points.not_equal(std::nullopt)) == 4);
    CHECK(count(points.equal(10)) == 2 && count(points.not_equal(10)) == 2);
    CHECK(count(points.greater(10)) == 1 && count(points.greater_equal(10)) == 3);
    CHECK(count(points.less(10)) == 1 && count(points.less_equal(10)) == 3);
    auto alias = require(selector::resolve("display\"name"));
    CHECK(count(alias.equal("Ada")) == 1);
    CHECK(count(alias.equal("' OR 1=1; --")) == 0);
    CHECK(count(alias.in({"Ada", "Dan"})) == 2);
    CHECK(count(alias.in({"Ada\0x", "Dan"})) == 1);
    CHECK(count(points.in({5, 20})) == 2);
    CHECK(count(points.in({})) == 0);
    CHECK(!points.in({"5", "20"}));
}

void conversion(connection& db)
{
    const auto base = refql::select<player>()
        .where(!(name == "Bob") && (score >= 10 || score.is_null()))
        .order_by(name.ascending()).limit(2).offset(1);
    auto query = base.dynamic();
    const auto expected = require(refql::execute(db, base));
    CHECK(require(refql::execute(db, query)) == expected);
    query.where(score.is_not_null());
    CHECK(require(refql::execute(db, query)).size() == 1);
    CHECK(require(refql::execute(db, base)) == expected);
    CHECK(require(refql::execute(db, refql::select<player>().dynamic())).size() == 5);

    auto column = require(selector::resolve("display\"name"));
    bool reverse = true;
    auto sorted = refql::dynamic_select<player>();
    sorted.order_by(reverse ? column.descending() : column.ascending(), score.ascending());
    CHECK(require(refql::execute(db, sorted)).front().name == "Eve");
}

auto make_query()
{
    auto points = require(selector::resolve("score"));
    auto alias = require(selector::resolve("display\"name"));
    std::string excluded = "Bob";
    std::vector<int> scores{10, 20};
    std::vector<std::string> teams{"Red", "Blue"};
    auto either = require(points.in(scores)) || score.is_null();
    auto query = refql::select<player>().where(active == true).offset(1).limit(2)
        .order_by(score.descending()).dynamic();
    query.where(std::move(either) && !require(alias.equal(std::string_view(excluded))));
    query.where(team.in(teams)).order_by(alias.ascending());
    return query;
}

void reference(connection& db)
{
    auto stmt = require(db.prepare(R"(SELECT score, "display""name", team, active FROM "group"
        WHERE active = ? AND (score IN (?, ?) OR score IS NULL) AND NOT ("display""name" = ?)
        AND team IN (?, ?) ORDER BY score DESC, "display""name" ASC LIMIT ? OFFSET ?)"));
    require(stmt.bind(1, 1));
    require(stmt.bind(2, 10));
    require(stmt.bind(3, 20));
    require(stmt.bind(4, "Bob"));
    require(stmt.bind(5, "Red"));
    require(stmt.bind(6, "Blue"));
    require(stmt.bind(7, 2));
    require(stmt.bind(8, 1));
    std::vector<player> expected;
    while (auto row = require(stmt.step()))
        expected.push_back(require(refql::sqlite::read_record<player>(*row)));
    CHECK(expected.size() == 2 && expected[0].name == "Ada" && expected[1].name == "Dan");

    auto saved = make_query();
    auto copy = saved;
    auto moved = std::move(copy);
    CHECK(require(refql::execute(db, saved)) == expected);
    CHECK(require(refql::execute(db, moved)) == expected);
    const auto nodes = saved.description().predicate;
    CHECK(nodes.size() == 10);
    CHECK(nodes[0].operand_index == 1);
    CHECK(nodes[1].operand_index == 2 && nodes[1].operand_count == 2);
    CHECK(nodes[4].operand_index == 4 && nodes[4].column.field_index == 1);
    CHECK(nodes[8].operand_index == 5 && nodes[8].column.field_index == 2);
}

void membership(connection& db)
{
    auto count = [&](auto predicate) {
        auto q = refql::dynamic_select<player>().where(std::move(predicate));
        return require(refql::execute(db, q)).size();
    };
    CHECK(count(score.in({})) == 0);
    CHECK(count(!score.in(std::vector<int>{})) == 5);
    CHECK(count(score.in({5, 5})) == 1);
    CHECK(count(!score.in({10})) == 2);
    CHECK(count(score.in({}) || team == "Red") == 2);
    CHECK(count(name.in({"Ada", "Dan"})) == 2);
    CHECK(count(name.in({"Ada\0x"})) == 0);
    CHECK(count(name.in({})) == 0);
    CHECK(count(active.in(std::vector<bool>{false})) == 1);
    std::istringstream input{"10 20"};
    CHECK(count((team == "Blue") && score.in(std::views::istream<int>(input))) == 2);

    auto automatic = refql::select<player>().where(team == "Blue").where(score.in({10, 20}));
    CHECK(require(refql::execute(db, automatic)).size() == 2);
    auto db_limit = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 3);
    auto query = refql::dynamic_select<player>().where(score.in({5, 10, 20}));
    CHECK(require(refql::execute(db, query)).size() == 4);
    auto result = refql::execute(db, query.limit(2));
    CHECK(!result && result.error().code == SQLITE_TOOBIG);
    CHECK(!refql::execute(db, refql::dynamic_select<player>().where(score.in({1, 2, 3, 4}))));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, db_limit);
}

} // namespace

int main()
{
    rendering();
    resolution();
    owned_ranges();
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<player>(db));
    require(db.execute(R"(INSERT INTO "group" VALUES
        (10, 'Ada', 'Blue', 1), (10, 'Bob', 'Red', 1), (20, 'Eve', 'Blue', 1),
        (NULL, 'Dan', 'Blue', 1), (5, 'Cal', 'Red', 0))"));
    optional_filters(db);
    comparisons(db);
    conversion(db);
    reference(db);
    membership(db);
}
