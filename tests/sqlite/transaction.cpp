#include "check.hpp"

#include <filesystem>
#include <type_traits>

using namespace refql::sqlite;
using test::require;

static_assert(!std::is_copy_constructible_v<transaction>);
static_assert(!std::is_copy_assignable_v<transaction>);
static_assert(std::is_nothrow_move_constructible_v<transaction>);
static_assert(!std::is_move_assignable_v<transaction>);

// Use rollback journaling so an exclusive writer also excludes readers.
static void locking(const std::string& path)
{
    auto first = require(connection::open(path));
    auto second = require(connection::open(path));
    {
        auto mode = require(first.prepare("PRAGMA journal_mode = DELETE"));
        CHECK(require(test::next(mode).text(0)) == "delete");
    }
    require(first.execute("CREATE TABLE sample(id INTEGER)"));
    auto read = require(second.prepare("SELECT count(*) FROM sample"));
    for (auto mode : {transaction_mode::deferred, transaction_mode::immediate, transaction_mode::exclusive}) {
        auto tx = require(first.begin_transaction(mode));
        CHECK(tx.active() && !first.begin_transaction(transaction_mode::immediate));
        auto writer = second.begin_transaction(transaction_mode::immediate);
        if (mode == transaction_mode::deferred) {
            CHECK(writer && writer->active());
            require(writer->rollback());
        } else {
            CHECK(!writer && writer.error().code == SQLITE_BUSY);
        }
        auto row = read.step();
        if (mode == transaction_mode::exclusive) {
            CHECK(!row && row.error().code == SQLITE_BUSY);
            CHECK(!read.reset()); // Reports the last step error and resets the VM.
        } else {
            CHECK(row && *row && require((**row).integer(0)) == 0);
            require(read.reset());
        }
        require(first.execute("INSERT INTO sample VALUES (1)"));
        // Scope exit rolls back and releases the lock for the next iteration.
    }
    CHECK(require(test::next(read).integer(0)) == 0);
    require(read.finalize());
    auto tx = require(second.begin_transaction(transaction_mode::exclusive));
    require(second.execute("INSERT INTO sample VALUES (2)"));
    require(tx.commit());
    auto verify = require(first.prepare("SELECT id FROM sample"));
    CHECK(require(test::next(verify).integer(0)) == 2);
}

int main()
{
    auto pattern = (std::filesystem::temp_directory_path() / "refql-locking-XXXXXX").string();
    CHECK(mkdtemp(pattern.data()) != nullptr);
    locking(pattern + "/locking.db");
    std::filesystem::remove_all(pattern);

    auto db = require(connection::open(":memory:"));
    CHECK(!db.begin_transaction(static_cast<transaction_mode>(99)));
    CHECK(sqlite3_get_autocommit(db.handle()));
    require(db.execute("CREATE TABLE t(id INTEGER PRIMARY KEY)"));
    auto count = [&] {
        auto query = require(db.prepare("SELECT count(*) FROM t"));
        return require(test::next(query).integer(0));
    };
    {
        auto tx = require(db.begin_transaction());
        CHECK(tx.active() && !db.close() && !db.begin_transaction());
        require(db.execute("INSERT INTO t VALUES (1)"));
        CHECK(count() == 1);
    }
    CHECK(count() == 0);
    {
        auto tx = require(db.begin_transaction());
        auto moved = std::move(tx);
        CHECK(!tx.active() && !tx.commit() && moved.active());
        require(db.execute("INSERT INTO t VALUES (1)"));
        require(moved.commit());
        CHECK(!moved.active() && !moved.rollback());
    }
    CHECK(count() == 1);
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("DELETE FROM t"));
        require(tx.rollback());
        CHECK(!tx.active() && !tx.commit());
    }
    CHECK(count() == 1);
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("INSERT INTO t VALUES (2)"));
        CHECK(!db.execute("INSERT OR ROLLBACK INTO t VALUES (1)"));
        CHECK(!tx.active() && !tx.commit());
    }
    CHECK(count() == 1);

    require(db.execute("PRAGMA foreign_keys = ON"));
    require(db.execute("CREATE TABLE child(parent REFERENCES t(id) DEFERRABLE INITIALLY DEFERRED)"));
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("INSERT INTO child VALUES (99)"));
        auto failed = tx.commit();
        CHECK(!failed && failed.error().extended_code == SQLITE_CONSTRAINT_FOREIGNKEY);
        CHECK(tx.active());
    }
    CHECK(sqlite3_get_autocommit(db.handle()));
    auto query = require(db.prepare("SELECT count(*) FROM child"));
    CHECK(require(test::next(query).integer(0)) == 0);

    auto retained = [] {
        auto local = require(connection::open(":memory:"));
        return require(local.begin_transaction());
    }();
    CHECK(retained.active());
    require(retained.rollback());
}
