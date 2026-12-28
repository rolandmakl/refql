#ifndef REFQL_TEST_SHARED_POOL_H
#define REFQL_TEST_SHARED_POOL_H

#include <memory>
#include <stdexcept>
#include <refql/connection_pool.hpp>

namespace test {

template<class Factory, class Options, class Count>
void scoped_pool(const Factory& factory, Options options, Count count)
{
    auto pool = require(refql::make_pool(factory));
    using db_type = refql::factory_connection_t<Factory>;
    auto check_count = [&](int expected) {
        auto actual = refql::with_connection(pool, [&](db_type& db) -> refql::result<int> {
            return count(db);
        });
        CHECK(require(std::move(actual)) == expected);
    };
    require(refql::with_connection(pool, [](db_type& db) -> refql::result<void> {
        require(db.execute("CREATE TEMP TABLE pool_parent(id INTEGER PRIMARY KEY)"));
        require(db.execute("CREATE TEMP TABLE pool_child(id INTEGER REFERENCES pool_parent(id) "
                           "DEFERRABLE INITIALLY DEFERRED)"));
        return {};
    }));
    auto inserted = refql::with_transaction(pool, options, [](db_type& db, auto& tx)
                                            -> refql::result<std::unique_ptr<int>> {
        require(db.execute("INSERT INTO pool_parent VALUES (1)"));
        auto mark = require(tx.make_savepoint());
        require(db.execute("INSERT INTO pool_parent VALUES (2)"));
        require(mark.rollback());
        require(mark.commit());
        return std::make_unique<int>(1);
    });
    CHECK(inserted && **inserted == 1);
    check_count(1);
    auto failed = refql::with_transaction(pool, [](db_type& db) -> refql::result<void> {
        require(db.execute("INSERT INTO pool_parent VALUES (2)"));
        return refql::unexpected(refql::error{42, 42, "declined", "callback"});
    });
    CHECK(!failed && failed.error().code == 42 && failed.error().operation == "callback");
    check_count(1);
    try {
        (void)refql::with_transaction(pool, [](db_type& db) -> refql::result<void> {
            require(db.execute("INSERT INTO pool_parent VALUES (3)"));
            throw std::runtime_error("rollback");
        });
        CHECK(false);
    } catch (const std::runtime_error&) {}
    check_count(1);

    // Both engines accept the statement and reject the deferred constraint at COMMIT.
    auto rejected = refql::with_transaction(pool, [](db_type& db) -> refql::result<int> {
        require(db.execute("INSERT INTO pool_parent VALUES (4)"));
        require(db.execute("INSERT INTO pool_child VALUES (404)"));
        return 42;
    });
    CHECK(!rejected && !refql::pool_error_of(rejected.error()));
    check_count(1);

    std::stop_source stopped;
    stopped.request_stop();
    auto cancelled = refql::with_transaction(pool, [](db_type&) -> refql::result<void> {
        CHECK(false);
        return {};
    }, stopped.get_token());
    CHECK(!cancelled && refql::pool_error_of(cancelled.error()) == refql::pool_errc::cancelled);
    auto stats = pool.stats();
    CHECK(stats.opens == 1 && stats.idle == 1 && stats.acquisitions == 9 && stats.reuses == 8);
    CHECK(stats.cancellations == 1 && stats.leased == 0 && stats.retired == 0);

    auto lease = require(pool.acquire());
    auto escaped = require(lease->prepare("SELECT 1"));
    lease.reset();
    CHECK(pool.stats().retired == 1 && pool.stats().discards == 1);
    require(pool.shutdown());
    CHECK(pool.stats().retired == 1 && pool.stats().closed);
    CHECK(!pool.try_acquire());
}

} // namespace test

#endif // REFQL_TEST_SHARED_POOL_H
