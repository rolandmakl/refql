#include "../sqlite/check.hpp"
#include <refql/crud.hpp>

#include <array>
#include <filesystem>

using namespace refql::sqlite;
using test::require;

struct event
{
    std::string label;
    [[=refql::primary_key{.generated = true}]] std::int64_t id = -1;
};

struct generated_only
{
    [[=refql::primary_key{.generated = true}, =refql::column{"k\"ey"}]] std::int64_t id;
};

struct number
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::uint64_t value;
};

struct supplied { [[=refql::primary_key{}]] std::int64_t id; };
struct unknown { using policy_category = unknown; };

template<class T, class Policy>
concept accepts = requires(connection& db, std::vector<T>& rows, Policy options) {
    refql::insert_many(db, rows, options);
    refql::prepare_insert_many<T>(db, rows.size(), options);
};
template<class Policy>
concept count_policy = requires(connection& db, std::vector<event>& rows, Policy options) {
    refql::insert_many(db, rows, refql::without_keys | options);
};
using settings = refql::policy_set<rowid_keys>;
static_assert(accepts<event, rowid_keys> && accepts<event, settings>);
static_assert(!accepts<supplied, rowid_keys> && !accepts<supplied, settings>);
static_assert(!accepts<event, decltype(rowid_keys{} | unknown{})>);
static_assert(!accepts<event, decltype(rowid_keys{} | refql::batch_size{})>);
static_assert(!count_policy<rowid_keys> && !count_policy<settings>);

std::int64_t count(connection& db)
{
    auto query = require(db.prepare("SELECT count(*) FROM main.event"));
    return require(test::next(query).integer(0));
}

void ordering()
{
    auto db = require(connection::open(":memory:"));
    const std::array input{event{"same"}, event{"same"}, event{"last"}};
    CHECK(require(refql::insert_many(db, std::span(input).first(0), rowid_keys{})).empty());
    CHECK(!refql::prepare_insert_many<event>(db, 0, rowid_keys{}));
    auto missing = refql::insert_many(db, input, rowid_keys{});
    CHECK(!missing && missing.error().message.contains("transaction"));
    require(refql::create_table<event>(db));
    require(refql::create_table<generated_only>(db));
    require(db.execute("CREATE TEMP TABLE event(id INT PRIMARY KEY DEFAULT 999, label TEXT)"));
    require(db.execute("CREATE TABLE audit(id INTEGER PRIMARY KEY)"));
    require(db.execute("INSERT INTO audit VALUES(900)"));
    require(db.execute(R"(CREATE TRIGGER main.log AFTER INSERT ON event
        WHEN NEW.label <> 'gap' BEGIN
            INSERT INTO audit VALUES(NULL);
            INSERT INTO event(label) VALUES('gap');
        END)"));
    auto plan = require(refql::prepare_insert_many<event>(db, input.size(), settings{rowid_keys{}}));
    static_assert(!std::copy_constructible<decltype(plan)>);
    auto moved = std::move(plan);
    CHECK(!moved.execute(input) && sqlite3_get_autocommit(db.handle()));
    for (auto mode : {transaction_mode::deferred, transaction_mode::immediate, transaction_mode::exclusive}) {
        auto tx = require(db.begin_transaction(mode));
        CHECK(!plan.execute(input) && !moved.execute(std::span(input).first(1)));
        require(db.execute("SAVEPOINT baseline"));
        auto expected = require(refql::insert_many(db, input));
        require(db.execute("ROLLBACK TO baseline"));
        CHECK(require(moved.execute(input)) == expected);
        CHECK(expected == std::vector<std::int64_t>({1, 3, 5}));
        require(db.execute("ROLLBACK TO baseline"));
        CHECK(require(refql::insert_many(db, input, rowid_keys{})) == expected);
        for (std::size_t i = 0; i < input.size(); ++i)
            CHECK(input[i].id == -1 && require(refql::find<event>(db, expected[i]))->label == input[i].label);
        auto defaults = require(refql::insert_many(db, std::array<generated_only, 3>{}, settings{rowid_keys{}}));
        CHECK(defaults == std::vector<std::int64_t>({1, 2, 3}));
        CHECK(tx.active());
        require(tx.rollback());
        CHECK(count(db) == 0);
    }
    CHECK(!db.close()); // The prepared operation retains the session.
    CHECK(require(refql::insert_many(db, input)).size() == input.size());
}

void recovery()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE event(id INTEGER PRIMARY KEY, label TEXT UNIQUE)"));
    require(db.execute(R"(CREATE TRIGGER skip BEFORE INSERT ON event
        WHEN NEW.label = 'skip' BEGIN SELECT RAISE(IGNORE); END)"));
    auto plan = require(refql::prepare_insert_many<event>(db, 2, rowid_keys{}));
    auto tx = require(db.begin_transaction());
    require(db.execute("INSERT INTO event VALUES (40, 'older')"));
    require(db.execute("SAVEPOINT batch"));
    auto skipped = plan.execute(std::array{event{"first"}, event{"skip"}});
    CHECK(!skipped && skipped.error().message.contains("input 1:") && count(db) == 2);
    require(db.execute("ROLLBACK TO batch"));
    auto conflict = plan.execute(std::array{event{"first"}, event{"first"}});
    CHECK(!conflict && conflict.error().extended_code == SQLITE_CONSTRAINT_UNIQUE);
    CHECK(count(db) == 2 && tx.active());
    require(db.execute("ROLLBACK TO batch"));
    CHECK(require(plan.execute(std::array{event{"first"}, event{"second"}})) == std::vector<std::int64_t>({41, 42}));
    require(tx.commit());
    CHECK(count(db) == 3);

    require(db.execute(R"(CREATE TRIGGER abort_batch BEFORE INSERT ON event
        WHEN NEW.label = 'abort' BEGIN SELECT RAISE(ROLLBACK, 'aborted'); END)"));
    {
        auto aborted = require(db.begin_transaction());
        CHECK(!plan.execute(std::array{event{"before"}, event{"abort"}}));
        CHECK(!aborted.active() && count(db) == 3);
    }

    require(refql::create_table<number>(db));
    auto numbers = require(refql::prepare_insert_many<number>(db, 2, rowid_keys{}));
    auto next = require(db.begin_transaction());
    auto failed = numbers.execute(std::array{number{0, 0}, number{0, UINT64_MAX}});
    CHECK(!failed && failed.error().message.contains("value") && failed.error().message.contains("input 1:"));
    CHECK(require(refql::list<number>(db)).size() == 1);
    require(next.rollback());
    auto retry = require(db.begin_transaction());
    CHECK(require(numbers.execute(std::array{number{0, 0}, number{0, 42}})).size() == 2);
    require(retry.commit());
}

void incompatible()
{
    for (auto sql : {
        "CREATE TABLE event(id INT PRIMARY KEY DEFAULT 999, label TEXT)",
        "CREATE TABLE event(id INTEGER PRIMARY KEY DESC, label TEXT)",
        "CREATE TABLE event(id INTEGER PRIMARY KEY, label TEXT) WITHOUT ROWID",
        "CREATE TABLE event(id INTEGER, label TEXT, PRIMARY KEY(id, label))",
        "CREATE TABLE event(other INTEGER PRIMARY KEY, label TEXT)",
        "CREATE TABLE event(other INTEGER PRIMARY KEY, id INTEGER AS (other+1), label TEXT)",
        "CREATE TABLE event(id INTEGER PRIMARY KEY, label TEXT) STRICT",
        "CREATE VIEW event AS SELECT 1 AS id, 'test' AS label"}) {
        auto db = require(connection::open(":memory:"));
        require(db.execute(sql));
        auto tx = require(db.begin_transaction());
        CHECK(!refql::insert_many(db, std::array{event{"test"}}, rowid_keys{}));
        CHECK(sqlite3_total_changes64(db.handle()) == 0 && tx.active());
    }
    if (sqlite3_compileoption_used("ENABLE_FTS5")) {
        auto db = require(connection::open(":memory:"));
        require(db.execute("CREATE VIRTUAL TABLE event USING fts5(id, label)"));
        auto tx = require(db.begin_transaction());
        CHECK(!refql::insert_many(db, std::array{event{"test"}}, rowid_keys{}));
        CHECK(count(db) == 0);
    }
}

auto native_plan(connection& db)
{
    auto table = describe_table(db, std::type_identity<event>{});
    return require(prepare_ordered_insert(db, table, rowid_keys{}, refql::ordered_use::prepared));
}

void reentry()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<event>(db));
    auto plan = native_plan(db);
    auto other = require(db.prepare("DELETE FROM event"));
    std::optional tx{require(db.begin_transaction())};
    CHECK(tx->active());
    auto bind = [&](auto& input) -> refql::result<void> {
        CHECK(!db.execute("DROP TABLE event") && !other.step() && !tx->commit());
        tx.reset();
        return input.writer.bind(1, "aborted");
    };
    auto read = [](const rowid_result&) -> refql::result<void> { return {}; };
    CHECK(!execute_ordered_insert(plan, {1, bind, read}));
    CHECK(sqlite3_get_autocommit(db.handle()) && count(db) == 0);
}

void stale_plan(const std::string& path)
{
    auto db = require(connection::open(path));
    {
        auto wal = require(db.prepare("PRAGMA journal_mode = WAL"));
        CHECK(require(test::next(wal).text(0)) == "wal");
    }
    require(refql::create_table<event>(db));
    auto second = require(connection::open(path));
    auto plan = require(refql::prepare_insert_many<event>(db, 1, rowid_keys{}));
    auto native = native_plan(db);
    auto tx = require(db.begin_transaction());
    auto change = [&](auto& input) -> refql::result<void> {
        CHECK(sqlite3_txn_state(db.handle(), "main") == SQLITE_TXN_READ);
        require(second.execute("DROP TABLE event"));
        require(second.execute("CREATE TABLE event(id INT PRIMARY KEY DEFAULT 999, label TEXT)"));
        return input.writer.bind(1, "stale");
    };
    auto read = [](const rowid_result&) -> refql::result<void> { return {}; };
    auto busy = execute_ordered_insert(native, {1, change, read});
    CHECK(!busy && busy.error().code == SQLITE_BUSY);
    require(tx.rollback());
    auto next = require(db.begin_transaction());
    const std::array rows{event{"test"}};
    CHECK(!plan.execute(rows) && count(db) == 0);
    require(next.rollback());
    require(second.execute("DROP TABLE event"));
    require(refql::create_table<event>(second));
    auto retry = require(db.begin_transaction());
    CHECK(require(plan.execute(rows)).front() == 1);
    require(retry.commit());
}

int main()
{
    ordering();
    recovery();
    incompatible();
    reentry();
    auto dir = (std::filesystem::temp_directory_path() / "refql-rowid-XXXXXX").string();
    CHECK(mkdtemp(dir.data()) != nullptr);
    stale_plan(dir + "/rowid.db");
    std::filesystem::remove_all(dir);
}
