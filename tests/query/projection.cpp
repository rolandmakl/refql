#include <refql/query.hpp>
#include "../sqlite/check.hpp"

#include <chrono>
#include <tuple>

using refql::field;
using refql::sqlite::connection;
using test::require;

namespace {

struct [[=refql::table{"group"}]] player
{
    [[=refql::transient{}]] std::string scratch;
    int id;
    std::string team;
    [[=refql::column{"display\"name"}]] std::string name;
    std::optional<int> score;
    std::chrono::sys_seconds created;
};

struct summary
{
    std::optional<int> score;
    [[=refql::column{"display\"name"}]] std::string label;
    [[=refql::transient{}]] int scratch = 7;

    bool operator==(const summary&) const = default;
};

constexpr auto id = field<^^player::id>;
constexpr auto name = field<^^player::name>;
constexpr auto team = field<^^player::team>;
constexpr auto score = field<^^player::score>;
constexpr auto created = field<^^player::created>;

auto ordered()
{
    return refql::select<player>().order_by(id.ascending());
}

void scalar(connection& db)
{
    auto base = ordered();
    const auto names = base.project(name);
    static_assert(std::same_as<decltype(names)::row_type, std::string>);
    static_assert(std::same_as<decltype(refql::execute(db, names)),
                               refql::result<std::vector<std::string>>>);
    CHECK(require(refql::execute(db, names)) == std::vector<std::string>({"Ada", "Dan", "Eve"}));
    auto scores = require(refql::execute(db, base.project(score)));
    static_assert(std::same_as<decltype(scores), std::vector<std::optional<int>>>);
    CHECK(scores == std::vector<std::optional<int>>({10, std::nullopt, 0}));
    CHECK(require(refql::execute(db, base.where(id < 0).project(id))).empty());
    CHECK(!refql::execute(db, base.limit(-1).project(id)));
    CHECK(require(refql::execute(db, base)).size() == 3);
}

void fields(connection& db)
{
    const auto query = ordered().where(id >= 1).offset(1).limit(2).project(name, team, score, created);
    using row = std::tuple<std::string, std::string, std::optional<int>, std::chrono::sys_seconds>;
    static_assert(std::same_as<decltype(query)::row_type, row>);

    auto rows = require(refql::execute(db, query));
    auto stmt = require(db.prepare(R"(SELECT "display""name", team, score, created
        FROM "group" WHERE id >= ? ORDER BY id LIMIT ? OFFSET ?)"));
    require(stmt.bind(1, 1));
    require(stmt.bind(2, 2));
    require(stmt.bind(3, 1));
    std::vector<row> expected;
    while (auto entry = require(stmt.step())) {
        using refql::sqlite::read_value;
        expected.emplace_back(require(read_value<std::string>(*entry, 0)),
                              require(read_value<std::string>(*entry, 1)),
                              require(read_value<std::optional<int>>(*entry, 2)),
                              require(read_value<std::chrono::sys_seconds>(*entry, 3)));
    }
    CHECK(rows == expected && rows.size() == 2);
    const auto& [label, group, points, time] = rows.front();
    CHECK(label == "Dan" && group == "Red" && !points && time.time_since_epoch().count() == 12);
}

auto saved()
{
    std::string value = "Blue";
    auto base = ordered().dynamic();
    base.where(team == std::string_view(value));
    auto query = base.project<summary>();
    base.where(id == 3);
    return query;
}

void records(connection& db)
{
    auto query = saved();
    static_assert(std::same_as<decltype(query)::row_type, summary>);
    auto moved = std::move(query);
    auto rows = require(refql::execute(db, moved));
    CHECK(rows == std::vector<summary>({{10, "Ada"}, {0, "Eve"}}));
    CHECK(require(refql::execute(db, moved)) == rows);
    auto single = ordered().where(id == 2).project<summary>();
    CHECK(require(refql::execute(db, single)) == std::vector<summary>({{std::nullopt, "Dan"}}));

    auto dynamic = refql::dynamic_select<player>();
    auto selected = require(refql::dynamic_field<player>::resolve("id"));
    dynamic.where(require(selected.in({1, 3}))).order_by(selected.descending());
    auto names = dynamic.project(name);
    auto pairs = std::move(dynamic).project(team, name);
    CHECK(require(refql::execute(db, names)) == std::vector<std::string>({"Eve", "Ada"}));
    auto values = require(refql::execute(db, pairs));
    CHECK(values.size() == 2 && values[0] == std::make_tuple("Blue", "Eve"));
}

void selective_reads()
{
    auto db = require(connection::open(":memory:"));
    // The table deliberately lacks two unselected columns. A full SELECT
    // followed by client-side slicing would fail here.
    require(db.execute(R"(CREATE TABLE "group"(id, "display""name", score))"));
    require(db.execute(R"(INSERT INTO "group" VALUES (1,'Ada',10),(2,'Dan','bad'))"));
    CHECK(!refql::execute(db, ordered()));
    auto rows = require(refql::execute(db, ordered().project(name)));
    CHECK(rows == std::vector<std::string>({"Ada", "Dan"}));
    CHECK(!refql::execute(db, ordered().project(created)));
    auto malformed = refql::execute(db, ordered().project(name, score));
    CHECK(!malformed && malformed.error().message.contains("score"));
    CHECK(!refql::execute(db, ordered().project(score)));
    CHECK(!refql::execute(db, ordered().project<summary>()));
    require(db.execute(R"(INSERT INTO "group" VALUES (3,NULL,4))"));
    CHECK(!refql::execute(db, ordered().project(name)));
    require(db.close());
    CHECK(rows[1] == "Dan");
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<player>(db));
    require(db.execute(R"(INSERT INTO "group" VALUES
        (1,'Blue','Ada',10,11), (2,'Red','Dan',NULL,12), (3,'Blue','Eve',0,13))"));
    scalar(db);
    fields(db);
    records(db);
    selective_reads();
}
