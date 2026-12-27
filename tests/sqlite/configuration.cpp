#include "check.hpp"
#include "../shared/temporary_directory.hpp"

using namespace refql::sqlite;
using namespace std::chrono_literals;
using namespace std::string_view_literals;
using test::require;

int main()
{
    test::temporary_directory dir;
    auto path = dir.file("file.db");
    CHECK(!version().empty());
    CHECK(threadsafe() == (sqlite3_threadsafe() != 0));
    (void)compile_options();
    CHECK(!connection::open(path, {.access = access_mode::read_only}));
    CHECK(!connection::open(path, {.access = access_mode::read_write}));
    CHECK(!connection::open(path, {.busy_timeout = -1ms}));
    CHECK(!connection::open(path, {.busy_timeout = std::chrono::milliseconds::max()}));
    CHECK(!connection::open(path, {.access = static_cast<access_mode>(42)}));
    auto db = require(connection::open(path));
    CHECK(!require(db.filename()).empty() && !require(db.read_only()));
    CHECK(require(get_busy_timeout(db)) == 0ms);
    require(set_busy_timeout(db, 3ms));
    CHECK(require(get_busy_timeout(db)) == 3ms && !set_busy_timeout(db, -2ms));
    require(set_journal_mode(db, journal_mode::wal));
    CHECK(require(get_journal_mode(db)) == journal_mode::wal);
    require(set_cache_size(db, -1024));
    CHECK(require(get_cache_size(db)) == -1024);
    require(set_temp_store(db, temp_store::memory));
    CHECK(require(get_temp_store(db)) == temp_store::memory);
    require(set_synchronous(db, synchronous::normal));
    CHECK(require(get_synchronous(db)) == synchronous::normal);
    require(set_wal_autocheckpoint(db, 256));
    CHECK(require(get_wal_autocheckpoint(db)) == 256);
    CHECK(!set_wal_autocheckpoint(db, -1));
    CHECK(!set_journal_mode(db, static_cast<journal_mode>(30)));
    require(db.execute("CREATE TABLE notes(id INTEGER PRIMARY KEY, title TEXT)"));
    require(db.execute("INSERT INTO notes VALUES(3, 'sample')"));
    CHECK(require(db.last_insert_rowid()) == 3 && require(db.changes()) == 1 && require(db.total_changes()) == 1);
    if (require(features(db)).serialization) {
        auto image = require(serialize(db));
        auto snapshot = require(deserialize(image));
        auto query = require(snapshot.prepare("SELECT title FROM notes WHERE id = 3"));
        CHECK(require(test::next(query).text(0)) == "sample");
        CHECK(require(get_journal_mode(db)) == journal_mode::wal);
    }
    auto info = require(checkpoint(db));
    CHECK(info.log_frames >= 0 && info.checkpointed_frames == info.log_frames);
    auto other = require(connection::open(path, {.access = access_mode::read_write, .busy_timeout = 2ms}));
    CHECK(require(get_busy_timeout(other)) == 2ms);
    auto tx = require(db.begin_transaction(transaction_mode::immediate));
    CHECK(!require(db.autocommit()));
    auto busy = other.begin_transaction(transaction_mode::immediate);
    CHECK(!busy && busy.error().code == SQLITE_BUSY);
    require(tx.rollback());
    CHECK(require(db.autocommit()));
    require(other.close());
    auto reader = require(connection::open(path, {.access = access_mode::read_only}));
    CHECK(require(reader.read_only()) && !reader.execute("DELETE FROM notes"));
    CHECK(!connection::open("file:" + path + "?mode=ro", {.access = access_mode::read_write, .uri = true}));
    require(reader.close());

    require(attach(db, ":memory:", "other' db"));
    auto files = require(list_databases(db));
    CHECK(files.size() >= 2 && files.back().name == "other' db");
    require(detach(db, "other' db"));
    CHECK(!attach(db, "bad\0path"sv, "ok") && !detach(db, "bad\0name"sv));
    CHECK(require(quick_check(db)).valid() && require(integrity_check(db)).valid());
    require(analyze(db));
    require(optimize(db));
    require(vacuum(db));
    auto target = dir.file("compact 'copy.db");
    require(vacuum_into(db, target));
    CHECK(!vacuum_into(db, target));
    auto copy = require(connection::open(target, {.access = access_mode::read_only}));
    CHECK(!require(explain_query_plan(copy, "SELECT * FROM notes WHERE id = 3")).empty());
    CHECK(!explain_query_plan(copy, "SELECT 1; DELETE FROM notes"));
    auto stmt = require(copy.prepare("SELECT * FROM notes"));
    CHECK(require(test::next(stmt).integer(0)) == 3);
    CHECK(require(stmt.statistics(true)).vm_steps > 0);
    CHECK(require(stmt.statistics()).vm_steps == 0);
    require(stmt.finalize());
    CHECK(!stmt.statistics());

    auto memory = require(connection::open(":memory:"));
    CHECK(!set_journal_mode(memory, journal_mode::wal));
    require(memory.close());
    CHECK(!memory.changes() && !checkpoint(memory) && !get_busy_timeout(memory));
}
