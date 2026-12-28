#include "check.hpp"
#include "../shared/pool.hpp"
#include "../shared/temporary_directory.hpp"

#include <future>
#include <refql/connection_pool.hpp>

using namespace refql::sqlite;
using namespace std::chrono_literals;
using test::require;

void policies(const connection_factory& factory)
{
    auto pool = require(refql::make_pool(factory, {.reset = refql::pool_reset_policy::backend,
        .validation = refql::pool_validation_policy::probe}));
    auto a = require(pool.acquire());
    auto handle = a->handle();
    require(set_busy_timeout(*a, 2ms));
    require(a->execute("PRAGMA foreign_keys=OFF"));
    a.reset();
    auto b = require(pool.acquire());
    CHECK(handle == b->handle() && require(get_busy_timeout(*b)) == 37ms);
    int enabled = 0;
    CHECK(sqlite3_db_config(handle, SQLITE_DBCONFIG_ENABLE_FKEY, -1, &enabled) == SQLITE_OK && enabled);
    {
        auto tx = require(b->begin_transaction());
        CHECK(!pool_reset(*b) && !pool_validate(*b) && tx.active());
        b.discard();
        CHECK(!pool.try_acquire());
    }
    auto c = require(pool.try_acquire());
    auto deny = [](void*, int action, const char*, const char*, const char*, const char*) {
        return action == SQLITE_SELECT ? SQLITE_DENY : SQLITE_OK;
    };
    CHECK(sqlite3_set_authorizer(c->handle(), deny, nullptr) == SQLITE_OK);
    c.reset();
    auto failed = pool.try_acquire();
    CHECK(!failed && failed.error().code == SQLITE_AUTH);
    CHECK(pool.try_acquire());

    auto replaced = require(refql::make_pool(factory, {.validation = refql::pool_validation_policy::probe,
        .replacement = refql::pool_replacement_policy::replace_once}));
    auto broken = require(replaced.acquire());
    CHECK(sqlite3_set_authorizer(broken->handle(), deny, nullptr) == SQLITE_OK);
    broken.reset();
    CHECK(replaced.try_acquire());
}

void affinity(const connection_factory& factory)
{
    auto pool = require(refql::make_pool(factory));
    auto worker = std::async(std::launch::async, [&] {
        auto check = [](const auto& outcome) {
            CHECK(!outcome && refql::pool_error_of(outcome.error()) == refql::pool_errc::wrong_thread);
        };
        check(pool.try_acquire());
        check(pool.acquire_for(1s));
        check(pool.acquire());
        check(pool.shutdown());
    });
    worker.get();
    auto a = require(pool.acquire());
    require(set_busy_timeout(*a, 2ms));
    auto wrong = std::async(std::launch::async, [lease = std::move(a)]() mutable {
        CHECK(!lease && !lease.operator->());
        lease.reset();
    });
    wrong.get();
    auto owner = require(pool.acquire_for(1s));
    CHECK(require(get_busy_timeout(*owner)) == 37ms);

    // A later local return must not bury an off-thread return holding a write lock.
    auto pair = require(refql::make_pool(factory, {.max_size = 2}));
    auto writer = require(pair.acquire());
    auto reader = require(pair.acquire());
    require(writer->execute("BEGIN IMMEDIATE"));
    std::async(std::launch::async, [lease = std::move(writer)]() mutable { lease.discard(); }).get();
    reader.reset();
    auto next = require(pair.acquire());
    require(next->execute("BEGIN IMMEDIATE"));
    require(next->execute("ROLLBACK"));
}

int main()
{
    test::temporary_directory dir;
    auto path = dir.file("pool.db");
    connection_factory factory{path, {.busy_timeout = 37ms}};
    auto db = require(factory.open());
    require(db.execute("CREATE TABLE t(id INTEGER)"));
    test::scoped_pool(factory, transaction_mode::immediate, [](connection& session) {
        auto rows = require(session.prepare("SELECT count(*) FROM pool_parent"));
        return int(require(test::next(rows).integer(0)));
    });
    policies(factory);
    affinity(factory);
    auto pool = require(refql::make_pool(require(db.factory()), {.min_size = 1, .max_size = 2}));
    auto a = require(pool.acquire());
    auto b = require(pool.try_acquire());
    CHECK(a->handle() != db.handle() && b->handle() != a->handle());
    CHECK(require(get_busy_timeout(a.get())) == 37ms);
    CHECK(!pool.try_acquire() && !pool.acquire_for(1ms));
    require(a->execute("INSERT INTO t VALUES (1)"));
    {
        auto stmt = require(b->prepare("SELECT id FROM t"));
        CHECK(require(test::next(stmt).integer(0)) == 1);
    }
    auto handle = a->handle();
    a.reset();
    auto reused = require(pool.try_acquire());
    CHECK(reused->handle() == handle);
    require(reused->execute("BEGIN"));
    require(reused->execute("INSERT INTO t VALUES (2)"));
    reused.reset();
    auto clean = require(pool.acquire());
    CHECK(require(clean->autocommit()));
    auto stmt = require(db.prepare("SELECT count(*) FROM t"));
    CHECK(require(test::next(stmt).integer(0)) == 1);

    // Misordered destruction must never make this statement's session available.
    require(set_busy_timeout(*clean, 4ms));
    {
        auto escaped = require(clean->prepare("SELECT 17"));
        clean.reset();
        CHECK(pool.stats().retired == 1 && pool.stats().leased == 1);
        CHECK(!pool.try_acquire() && !pool.acquire_for(1ms));
        CHECK(require(test::next(escaped).integer(0)) == 17);
    }
    CHECK(pool.stats().retired == 0 && pool.stats().total == 1);
    auto separate = require(pool.try_acquire());
    CHECK(require(get_busy_timeout(*separate)) == 37ms);
    require(set_busy_timeout(*separate, 9ms));
    separate.discard();
    auto fresh = require(pool.acquire());
    CHECK(require(get_busy_timeout(*fresh)) == 37ms);
    require(fresh->close());
    fresh.reset();
    CHECK(require(pool.acquire())->handle());

    auto missing = refql::make_pool(connection_factory{dir.file("missing.db"),
        {.access = access_mode::read_only}}, {.min_size = 1});
    CHECK(!missing && missing.error().operation == "open");
}
