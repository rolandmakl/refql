#include <refql/crud.hpp>
#include "../sqlite/check.hpp"
#include "../schema/relations.hpp"

#include <filesystem>
#include <limits>

using test::require;
using refql::sqlite::connection;

namespace {

struct note
{
    [[=refql::unique{}]] std::string title;
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::optional<int> score;
};

struct [[=refql::table{"group \"by"}]] label
{
    [[=refql::column{"select"}]] std::optional<std::string> value;
    [[=refql::primary_key{}, =refql::column{"key\"word"}]] std::string name;
    [[=refql::transient{}]] std::string_view cache = "fresh";
    std::vector<std::byte> bytes;
};

struct token { [[=refql::primary_key{.generated = true}]] std::int64_t id{}; };
struct event { std::string text; };
struct counter { [[=refql::primary_key{}]] int id; std::uint64_t total; };

template<class T>
concept updatable = requires(connection& db, const T& object) { refql::update(db, object); };

template<class T, class K>
concept lookup = requires(connection& db, K key) {
    refql::find<T>(db, key);
    refql::erase<T>(db, key);
};

static_assert(std::same_as<refql::key_type_t<note>, std::int64_t>);
static_assert(std::same_as<refql::key_type_t<label>, std::string>);
static_assert(!refql::crud_entity<event> && !updatable<token> && updatable<note>);
static_assert(lookup<note, int> && !lookup<note, double> && !lookup<note, std::string>);
static_assert(!lookup<counter, std::int64_t>);

void generated(connection& db)
{
    require(refql::create_table<note>(db));
    CHECK(require(refql::validate_table<note>(db)).valid());
    CHECK(require(refql::list<note>(db)).empty());
    note row{"hello", 97, {}};
    auto id = require(refql::insert(db, row));
    CHECK(id == 1 && row.id == 97);
    CHECK(!require(refql::find<note>(db, row.id)));
    CHECK(require(refql::find<note>(db, 1)).value().title == row.title);
    auto duplicate = refql::insert(db, row);
    CHECK(!duplicate && duplicate.error().extended_code == SQLITE_CONSTRAINT_UNIQUE);
    row.id = id;
    row.title = "changed";
    row.score = 7;
    CHECK(require(refql::update(db, row)) == 1);
    auto rows = require(refql::list<note>(db));
    CHECK(rows.size() == 1 && rows[0].score == 7 && rows[0].id == id);
    CHECK(rows[0].title == "changed");
    CHECK(require(refql::erase<note>(db, id)) == 1);
    CHECK(require(refql::erase<note>(db, id)) == 0);
    CHECK(require(refql::update(db, row)) == 0);
    CHECK(!require(refql::find<note>(db, id)));

    require(refql::create_table<token>(db));
    CHECK(require(refql::insert(db, token{})) == 1);
    CHECK(require(refql::insert(db, token{1})) == 2);
    CHECK(require(refql::find<token>(db, 2)).value().id == 2);
}

void assigned(connection& db)
{
    require(refql::create_table<label>(db));
    label row{std::string("a\0b", 3), "x' OR 1=1; DROP TABLE note; --", "local", {std::byte{42}}};
    CHECK(require(refql::insert(db, row)) == row.name);
    auto duplicate = refql::insert(db, row);
    CHECK(!duplicate && duplicate.error().extended_code == SQLITE_CONSTRAINT_PRIMARYKEY);
    auto found = require(refql::find<label>(db, row.name)).value();
    CHECK(found.value == row.value && found.bytes == row.bytes && found.cache == "fresh");
    row.value.reset();
    row.bytes.clear();
    CHECK(require(refql::update(db, row)) == 1);
    CHECK(!require(refql::find<label>(db, row.name)).value().value);
    CHECK(require(refql::insert(db, label{{}, "second", {}, {}})) == "second");
    CHECK(require(refql::erase<label>(db, row.name)) == 1);
    CHECK(require(refql::find<label>(db, "second")).has_value());
    CHECK(require(refql::list<label>(db)).size() == 1);
    CHECK(require(refql::validate_table<note>(db)).valid());
}

void failures(connection& db)
{
    require(refql::create_table<counter>(db));
    CHECK(!refql::insert(db, counter{1, std::numeric_limits<std::uint64_t>::max()}));
    CHECK(require(refql::list<counter>(db)).empty());
    {
        auto insert = require(refql::prepare_insert<counter>(db));
        CHECK(!insert.execute({42, std::numeric_limits<std::uint64_t>::max()}));
        CHECK(require(insert.execute({2, 20})) == 2);
        CHECK(require(refql::erase<counter>(db, 2)) == 1);
    }
    require(db.execute("INSERT INTO counter VALUES(1, 'not a number')"));
    auto invalid = refql::find<counter>(db, 1);
    CHECK(!invalid && invalid.error().code == SQLITE_MISMATCH);
    CHECK(!refql::list<counter>(db));
    {
        auto list = require(refql::prepare_list<counter>(db));
        CHECK(!list.execute());
        require(db.execute("UPDATE counter SET total = 10"));
        CHECK(require(list.execute()).front().total == 10);
    }
    require(db.execute("CREATE TRIGGER skip BEFORE INSERT ON note BEGIN SELECT RAISE(IGNORE); END"));
    CHECK(!refql::insert(db, note{"ignored", 0, {}}));
    require(db.execute("DROP TRIGGER skip"));
    require(db.execute("DROP TABLE counter"));
    CHECK(!refql::find<counter>(db, 1));
    require(db.execute("CREATE TABLE counter(id INT, total INTEGER)"));
    require(db.execute("INSERT INTO counter VALUES(1,1),(1,2)"));
    CHECK(!refql::find<counter>(db, 1));
    CHECK(require(refql::update(db, counter{1, 3})) == 2);
    CHECK(require(refql::erase<counter>(db, 1)) == 2);
    require(db.execute("DROP TABLE counter"));
    CHECK(!refql::erase<counter>(db, 1));
    CHECK(!refql::update(db, counter{1, 2}));
}

void relations(connection& db)
{
    using namespace fixtures;
    require(refql::create_table<group>(db));
    require(refql::create_table<membership>(db));
    CHECK(!refql::insert(db, membership{1, 7, {}}));
    CHECK(require(refql::insert(db, group{7, "alpha", 1})) == 7);
    require(refql::insert(db, group{8, "beta", 2}));
    require(refql::insert(db, membership{1, 7, "beta"}));
    CHECK(!refql::erase<group>(db, 7));
    CHECK(require(refql::update(db, group{8, "renamed", 3})) == 1);
    CHECK(require(refql::find<membership>(db, 1)).value().sponsor == "renamed");
    CHECK(require(refql::erase<group>(db, 8)) == 1);
    CHECK(!require(refql::find<membership>(db, 1)).value().sponsor);
}

void existing()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE token(id INTEGER PRIMARY KEY DESC)"));
    CHECK(!require(refql::validate_table<token>(db)).valid());
    require(db.execute("DROP TABLE token"));
    require(db.execute("CREATE TABLE token(other INTEGER)"));
    CHECK(!refql::insert(db, token{}));
    {
        auto check = require(db.prepare("SELECT count(*) FROM token"));
        CHECK(require(test::next(check).integer(0)) == 0);
    }
    require(db.execute("DROP TABLE token"));
    require(db.execute("CREATE TABLE token(id INT NOT NULL PRIMARY KEY)"));
    CHECK(!require(refql::validate_table<token>(db, refql::validation_mode::compatible)).valid());
    require(db.execute("CREATE TABLE note(extra TEXT, score INTEGER, id INTEGER PRIMARY KEY, "
                       "title TEXT UNIQUE NOT NULL)"));
    CHECK(require(refql::validate_table<note>(db, refql::validation_mode::compatible)).valid());
    require(db.execute("CREATE TEMP TABLE note(unrelated TEXT)"));
    auto id = require(refql::insert(db, note{"main", 0, 5}));
    CHECK(require(refql::find<note>(db, id)).value().score == 5);
    CHECK(require(refql::update(db, note{"main", id, 6})) == 1);
    CHECK(require(refql::list<note>(db)).at(0).score == 6);
    CHECK(require(refql::erase<note>(db, id)) == 1);
}

void persistence()
{
    namespace fs = std::filesystem;
    auto dir = (fs::temp_directory_path() / "refql-crud-XXXXXX").string();
    CHECK(mkdtemp(dir.data()) != nullptr);
    auto path = (fs::path(dir) / "notes.db").string();
    std::int64_t key;
    {
        auto db = require(connection::open(path));
        require(refql::create_table<note>(db));
        auto tx = require(db.begin_transaction());
        key = require(refql::insert(db, note{"saved", 0, {}}));
        require(tx.commit());
        auto batch = require(db.begin_transaction());
        require(refql::insert(db, note{"discarded", 0, {}}));
        CHECK(!refql::insert(db, note{"saved", 0, {}}));
        CHECK(batch.active() && require(refql::list<note>(db)).size() == 2);
        require(batch.rollback());
    }
    {
        auto db = require(connection::open(path));
        CHECK(require(refql::list<note>(db)).size() == 1);
        CHECK(require(refql::find<note>(db, key)).value().title == "saved");
        require(db.close());
        CHECK(!refql::insert(db, note{}));
    }
    fs::remove_all(dir);
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    generated(db);
    assigned(db);
    failures(db);
    relations(db);
    existing();
    persistence();
}
