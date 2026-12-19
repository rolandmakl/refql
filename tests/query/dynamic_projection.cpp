#include <refql/query.hpp>
#include "../sqlite/check.hpp"

#include <array>
#include <ranges>
#include <variant>

using refql::field;
using refql::sqlite::connection;
using test::require;

namespace {

using bytes = std::vector<std::byte>;

struct [[=refql::table{"group"}]] player
{
    [[=refql::transient{}]] std::string_view cache;
    std::string team;
    [[=refql::column{"display\"name"}]] std::string name;
    std::optional<int> score;
    int id;
    bytes avatar;
};

using column = refql::dynamic_field<player>;
using row = refql::dynamic_row<player>;
using rows = std::vector<row>;

static_assert(std::same_as<row::value_type,
    std::variant<std::string, std::string, std::optional<int>, int, bytes>>);
static_assert(std::same_as<decltype(std::declval<const row&>().get<^^player::score>()),
                           refql::result<std::optional<int>>>);

constexpr auto id = field<^^player::id>;
constexpr auto name = field<^^player::name>;
constexpr auto team = field<^^player::team>;
constexpr auto score = field<^^player::score>;

column select_column(std::string_view input)
{
    return require(column::resolve(input));
}

auto ordered()
{
    return refql::select<player>().order_by(id.ascending());
}

template<class R>
concept borrow_name = requires(R&& r) { std::forward<R>(r).get_ref(name); };
static_assert(borrow_name<const row&> && borrow_name<row&> && !borrow_name<row> && !borrow_name<const row>);

void validation()
{
    for (auto invalid : {"cache", "name", "missing", "team, id", "team DESC", "id; DROP TABLE users"})
        CHECK(!column::resolve(invalid));
    auto first = select_column("team");
    auto second = select_column("display\"name");
    CHECK(!ordered().project(std::vector<column>{}));
    CHECK(!ordered().project({}));
    CHECK(!ordered().project(first, second, first));
    CHECK(!ordered().dynamic().project(std::array{first, first}));
    CHECK(ordered().project({second, first}));
}

void compare(connection& db)
{
    auto label = select_column("display\"name");
    auto group = select_column("team");
    auto points = select_column("score");
    auto base = ordered().where(id >= 1).offset(1).limit(2);

    auto query = require(base.project(label, points, group));
    static_assert(std::same_as<decltype(query)::row_type, row>);
    static_assert(std::same_as<decltype(refql::execute(db, query)), refql::result<rows>>);
    auto selected = require(refql::execute(db, query));
    auto expected = require(refql::execute(db, base.project(name, score, team)));
    CHECK(selected.size() == expected.size() && selected.size() == 2);
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const auto& entry = selected[i];
        const auto& [expected_name, expected_score, expected_team] = expected[i];
        CHECK(entry.size() == 3);
        auto values = entry.values();
        CHECK(values[0].index() == 1 && values[1].index() == 2 && values[2].index() == 0);
        CHECK(std::get<1>(values[0]) == expected_name);
        CHECK(std::get<2>(values[1]) == expected_score);
        CHECK(std::get<0>(values[2]) == expected_team);
        CHECK(require(entry.get<^^player::name>()) == expected_name);
        CHECK(require(entry.get<^^player::team>()) == expected_team);
        CHECK(require(entry.get<^^player::score>()) == expected_score);
        CHECK(&require(entry.get_ref(name)).get() == &std::get<1>(values[0]));
        CHECK(&require(entry.get_ref(label)).get() == &values[0]);
        CHECK(!entry.get_ref(id));
        CHECK(require(entry.get(label)) == values[0]);
        CHECK(require(entry.get(group)) == values[2]);
    }
    auto null = selected[0].get<^^player::score>();
    CHECK(null && !null->has_value());
    CHECK(!std::get<2>(require(selected[0].get(points))));
    auto zero = selected[1].get<^^player::score>();
    CHECK(zero && zero->has_value() && **zero == 0);
    auto missing = selected[0].get<^^player::id>();
    CHECK(!missing && missing.error().message.contains("id"));
    CHECK(!selected[0].get(select_column("id")));

    auto single = require(base.project(label));
    static_assert(std::same_as<decltype(query), decltype(single)>);
    auto one = require(refql::execute(db, single));
    CHECK(one[0].size() == 1 && require(one[0].get<^^player::name>()) == "Dan");
    CHECK(!one[0].get<^^player::score>() && !one[0].get(points));
    CHECK(!one[0].get<^^player::team>() && !one[0].get(group));
    CHECK(require(refql::execute(db, require(ordered().where(id < 0).project(label)))).empty());

    const std::array all{select_column("id"), group, label, points, select_column("avatar")};
    auto full = require(base.project(all | std::views::reverse));
    auto complete = require(refql::execute(db, full));
    CHECK(complete.front().size() == all.size());
    CHECK(complete.front().values().front().index() == 4);
    CHECK(complete.front().values().back().index() == 3);
    CHECK(require(std::move(one[0]).take(name)) == "Dan");
    CHECK(std::get<1>(require(std::move(selected[0]).take(label))) == "Dan");
    CHECK(!std::move(selected[1]).take(id));
    auto stream = require(refql::stream(db, std::move(query)));
    CHECK(require(require(stream.next())->get(name)) == "Dan");
}

auto saved_query()
{
    auto base = refql::dynamic_select<player>();
    auto key = select_column("id");
    base.where(require(key.in({1, 3}))).order_by(key.descending());
    std::vector<column> columns{select_column("avatar"), select_column("display\"name")};
    auto projected = require(base.project(columns));
    columns.clear();
    base.where(id == 3);
    return projected;
}

rows read_players()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<player>(db));
    require(db.execute(R"(INSERT INTO "group" VALUES
        ('Blue','Ada',10,1,x'0012'), ('Red','Dan',NULL,2,x'01'), ('Blue','Eve',0,3,x''))"));
    compare(db);

    auto saved = saved_query();
    auto copy = saved;
    auto moved = std::move(copy);
    CHECK(!refql::execute(db, copy));
    auto result = require(refql::execute(db, moved));
    CHECK(result.size() == 2 && require(refql::execute(db, saved)).size() == 2);
    require(db.close());
    return result;
}

void ownership()
{
    auto result = read_players();
    auto copy = result[1];
    CHECK(require(result[0].get<^^player::avatar>()).empty());
    CHECK(require(result[0].get<^^player::name>()) == "Eve");
    result.clear();
    CHECK(require(copy.get<^^player::name>()) == "Ada");
    auto avatar = require(copy.get(select_column("avatar")));
    CHECK(std::get<4>(avatar) == bytes({std::byte{0}, std::byte{0x12}}));
}

void errors(connection& db)
{
    // The unselected columns are absent from this table.
    require(db.execute(R"(CREATE TABLE "group"(id, score))"));
    require(db.execute(R"(INSERT INTO "group" VALUES (1,10),(2,'bad'),(3,NULL))"));
    auto key = select_column("id");
    auto points = select_column("score");
    auto keys = require(ordered().project(std::views::single(key)));
    CHECK(require(refql::execute(db, keys)).size() == 3);
    auto bad = refql::execute(db, require(ordered().project(key, points)));
    CHECK(!bad && bad.error().message.contains("score"));
    auto batch = refql::execute_batch(db, require(ordered().project(key, points)));
    CHECK(!batch && batch.error().message == bad.error().message);
    CHECK(!refql::execute_batch(db, require(ordered().limit(-1).project(key))));
    CHECK(!refql::execute(db, require(ordered().project(select_column("team")))));
    CHECK(!refql::execute(db, require(ordered().limit(-1).project(key))));
    require(db.execute(R"(INSERT INTO "group" VALUES (NULL,1))"));
    CHECK(!refql::execute(db, keys));
}

} // namespace

int main()
{
    validation();
    ownership();
    auto db = require(connection::open(":memory:"));
    errors(db);
}
