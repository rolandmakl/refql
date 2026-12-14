#include "check.hpp"

#include <filesystem>
#include <type_traits>

using namespace refql::sqlite;
using test::require;
namespace fs = std::filesystem;

static_assert(!std::is_copy_constructible_v<connection>);
static_assert(!std::is_copy_assignable_v<connection>);
static_assert(std::is_nothrow_move_constructible_v<connection>);
static_assert(std::is_nothrow_move_assignable_v<connection>);

int main()
{
    using namespace std::string_view_literals;
    CHECK(!connection::open("file\0name"sv));
    auto db = require(connection::open(":memory:"));
    auto invalid = db.prepare("SELEC bad syntax");
    CHECK(!invalid && invalid.error().code == SQLITE_ERROR);
    CHECK(invalid.error().operation == "prepare");
    CHECK(!invalid.error().message.empty());
    CHECK(!db.prepare(""));
    CHECK(!db.prepare("-- only a comment"));
    CHECK(!db.prepare("SELECT 1\0;"sv));
    CHECK(!db.execute("CREATE TABLE t(id); DROP TABLE t"));
    require(db.execute("CREATE TABLE t(id); "));
    CHECK(!db.execute("SELECT id FROM t"));

    auto stmt = require(db.prepare("SELECT 42"));
    auto moved = std::move(db);
    CHECK(!db.handle() && !db.prepare("SELECT 1"));
    CHECK(!db.begin_transaction());
    CHECK(sqlite3_db_handle(stmt.handle()) == moved.handle());
    auto busy = moved.close();
    CHECK(!busy && busy.error().code == SQLITE_BUSY);
    CHECK(require(test::next(stmt).integer(0)) == 42);
    require(stmt.finalize());
    require(moved.close());
    require(moved.close());
    CHECK(!moved.handle());

    auto retained = [] {
        auto local = require(connection::open(":memory:"));
        return require(local.prepare("SELECT 17"));
    }();
    CHECK(require(test::next(retained).integer(0)) == 17);
    auto owner = require(connection::open(":memory:"));
    auto old_query = require(owner.prepare("SELECT 8"));
    owner = require(connection::open(":memory:"));
    require(owner.close());
    CHECK(require(test::next(old_query).integer(0)) == 8);

    // Allocate an isolated directory for the file and SQLite sidecar files.
    auto pattern = (fs::temp_directory_path() / "refql-XXXXXX").string();
    CHECK(mkdtemp(pattern.data()) != nullptr);
    fs::path dir(pattern);
    auto missing = connection::open((dir / "missing" / "data.db").string());
    CHECK(!missing && missing.error().code == SQLITE_CANTOPEN);
    auto path = (dir / "data.db").string();
    {
        auto file = require(connection::open(path));
        require(file.execute("CREATE TABLE notes(body TEXT)"));
        auto tx = require(file.begin_transaction());
        auto insert = require(file.prepare("INSERT INTO notes VALUES (?)"));
        require(insert.bind(1, "persisted"));
        require(insert.execute());
        require(tx.commit());
    }
    {
        auto reopened = require(connection::open(path));
        auto query = require(reopened.prepare("SELECT body FROM notes"));
        CHECK(require(test::next(query).text(0)) == "persisted");
        CHECK(!require(query.step()));
    }
    fs::remove_all(dir);
}
