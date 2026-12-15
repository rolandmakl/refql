#include <refql/query.hpp>
#include "../sqlite/check.hpp"

#include <limits>
#include <ranges>

using test::require;
using refql::field;
using refql::sqlite::connection;

namespace {

struct player
{
    int id;
    std::string name;
    std::optional<int> score;
    bool operator==(const player&) const = default;
};

struct summary
{
    std::optional<int> score;
    std::string name;
    bool operator==(const summary&) const = default;
};

constexpr auto id = field<^^player::id>;
constexpr auto name = field<^^player::name>;
constexpr auto score = field<^^player::score>;

auto ordered()
{
    return refql::select<player>().order_by(id.ascending());
}

connection database()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<player>(db));
    require(db.execute("INSERT INTO player VALUES (1,'Ada',10),(2,'Dan',NULL),(3,'Eve',20)"));
    return db;
}

void equivalent(connection& db, const auto& query)
{
    auto eager = require(refql::execute(db, query));
    auto lazy = require(refql::stream(db, query));
    static_assert(std::ranges::input_range<decltype(lazy)>);
    static_assert(!std::ranges::forward_range<decltype(lazy)>);
    static_assert(!std::ranges::borrowed_range<decltype(lazy)>);
    static_assert(std::movable<decltype(lazy)> && !std::copyable<decltype(lazy)>);
    using row = typename decltype(lazy)::row_type;
    static_assert(std::same_as<std::ranges::range_value_t<decltype(lazy)>, refql::result<row>>);
    static_assert(std::same_as<decltype(lazy.next()), refql::result<std::optional<row>>>);

    std::vector<row> collected;
    for (auto&& item : lazy)
        collected.push_back(require(std::move(item)));
    CHECK(collected == eager);
    CHECK(!require(lazy.next()));
    CHECK(lazy.begin() == lazy.end());
    CHECK(sqlite3_next_stmt(db.handle(), nullptr) == nullptr);
}

void projections()
{
    auto db = database();
    auto base = ordered();
    equivalent(db, base);
    equivalent(db, base.where(id < 0));
    equivalent(db, base.limit(0));
    equivalent(db, base.project(score));
    equivalent(db, base.where(name != "Dan").project(score, name));
    equivalent(db, base.dynamic().where(id.in({1, 2, 3})).offset(1).limit(2).project<summary>());
    equivalent(db, refql::dynamic_select<player>().where(score.is_null()));

    auto runtime = require(base.project(require(refql::dynamic_field<player>::resolve("name")),
                                        require(refql::dynamic_field<player>::resolve("score"))));
    auto expected = require(refql::execute(db, runtime));
    auto streamed = require(refql::stream(db, runtime));
    std::size_t index = 0;
    for (const auto& entry : streamed) {
        CHECK(entry && index < expected.size());
        CHECK(std::ranges::equal(entry->values(), expected[index].values()));
        ++index;
    }
    CHECK(index == expected.size());

    auto nullable = require(refql::stream(db, base.where(id == 2).project(score)));
    auto item = require(nullable.next());
    CHECK(item.has_value() && !item->has_value());
    CHECK(!require(nullable.next()));
}

auto detached()
{
    auto db = database();
    using selector = refql::dynamic_field<player>;
    auto label = require(selector::resolve("name"));
    auto points = require(selector::resolve("score"));
    std::string excluded = "Eve";
    auto query = require(ordered().dynamic().where(name != std::string_view(excluded))
                             .project(points, label));
    return require(refql::stream(db, query));
}

void lifetime()
{
    auto rows = detached();
    auto first = require(rows.next()).value();
    auto moved = std::move(rows);
    CHECK(!require(rows.next()));
    require(rows.close());
    auto second = require(moved.next()).value();
    CHECK(!require(moved.next()));
    CHECK(require(first.get<^^player::name>()) == "Ada");
    CHECK(require(first.get<^^player::score>()) == 10);
    CHECK(require(second.get<^^player::name>()) == "Dan");
    CHECK(!require(second.get<^^player::score>()));
    CHECK(!second.get<^^player::id>());
}

void early_exit()
{
    auto db = database();
    {
        auto rows = require(refql::stream(db, ordered()));
        auto busy = db.close();
        CHECK(!busy && busy.error().code == SQLITE_BUSY);
        auto* stmt = sqlite3_next_stmt(db.handle(), nullptr);
        CHECK(stmt && !sqlite3_stmt_busy(stmt));
        for (auto&& row : rows) {
            CHECK(row && row->id == 1);
            break;
        }
        CHECK(sqlite3_stmt_busy(stmt));
        CHECK(require(rows.next()).value().id == 2);
    }
    CHECK(sqlite3_next_stmt(db.handle(), nullptr) == nullptr);
    auto rows = require(refql::stream(db, ordered()));
    auto current = rows.begin();
    CHECK((*current)->id == 1);
    auto previous = current;
    ++current;
    CHECK(previous == rows.end() && (*current)->id == 2);
    auto final = require(rows.next()).value();
    CHECK(current == rows.end() && final.id == 3);
    require(rows.close());
    require(rows.close());
    CHECK(!require(rows.next()));
    require(db.close());
    CHECK(final.name == "Eve");
}

void moves()
{
    auto db = database();
    auto other = database();
    auto source = require(refql::stream(db, ordered()));
    auto target = require(refql::stream(other, ordered()));
    auto before = source.begin();
    auto replaced = target.begin();
    target = std::move(source);
    CHECK(before == source.end() && replaced == target.end());
    require(other.close());
    CHECK(require(target.next()).value().id == 2);
    auto last = target.begin();
    CHECK((*last)->id == 3);
    require(target.close());
    CHECK(last == target.end());
    require(db.close());
}

void opening_errors()
{
    auto db = require(connection::open(":memory:"));
    CHECK(!refql::stream(db, ordered()));
    CHECK(!refql::stream(db, ordered().offset(-1)));
    struct large { std::uint64_t value; };
    require(refql::create_table<large>(db));
    auto too_big = refql::select<large>().where(
        field<^^large::value> == std::numeric_limits<std::uint64_t>::max());
    auto invalid = refql::stream(db, too_big);
    CHECK(!invalid && invalid.error().code == SQLITE_RANGE);
    require(db.close());
    CHECK(!refql::stream(db, ordered()));
}

void iteration_errors()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE player(id,name,score)"));
    require(db.execute("INSERT INTO player VALUES (1,'Ada',10),(2,'Dan','bad'),(3,'Eve',30)"));
    auto query = ordered().project(score);
    auto rows = require(refql::stream(db, query));
    CHECK(require(rows.next()).value() == 10);
    auto failure = rows.next();
    CHECK(!failure && failure.error().message.contains("score"));
    CHECK(!require(rows.next()));

    auto range = require(refql::stream(db, query));
    int count = 0;
    for (const auto& item : range) {
        if (count++ == 0)
            CHECK(item && *item == 10);
        else
            CHECK(!item && item.error().message.contains("score"));
    }
    CHECK(count == 2 && !require(range.next()));
    CHECK(!refql::execute(db, query));

    // SQLite raises integer overflow only when stepping the second branch.
    require(db.execute("DROP TABLE player"));
    require(db.execute("CREATE VIEW player AS SELECT 1 AS id UNION ALL SELECT abs(-9223372036854775808)"));
    auto broken = require(refql::stream(db, refql::select<player>().project(id)));
    CHECK(require(broken.next()).value() == 1);
    auto error = broken.next();
    CHECK(!error && error.error().operation == "step");
    CHECK(!require(broken.next()));
    require(db.close());
}

void many_rows()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE VIEW player AS WITH RECURSIVE seq(id) AS ("
                       "VALUES(1) UNION ALL SELECT id+1 FROM seq WHERE id < 50000) SELECT id FROM seq"));
    auto query = refql::select<player>().project(id);
    auto rows = require(refql::stream(db, query));
    std::int64_t sum = 0;
    for (const auto& value : rows) {
        CHECK(value);
        sum += *value;
    }
    CHECK(sum == 50000LL * 50001 / 2);
    auto prefix = require(refql::stream(db, query));
    sum = 0;
    for (const auto& value : prefix | std::views::take(3))
        sum += value.value();
    CHECK(sum == 6);
    require(prefix.close());
    require(db.close());
}

} // namespace

int main()
{
    projections();
    lifetime();
    early_exit();
    moves();
    opening_errors();
    iteration_errors();
    many_rows();
}
