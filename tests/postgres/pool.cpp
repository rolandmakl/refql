#include "check.hpp"
#include "../shared/pool.hpp"

#include <future>
#include <latch>
#include <refql/connection_pool.hpp>

using namespace refql::postgres;
using namespace std::chrono_literals;
using test::require;

void policies(connection& admin, const connection_factory& factory)
{
    auto pool = require(refql::make_pool(factory, {.reset = refql::pool_reset_policy::backend,
        .validation = refql::pool_validation_policy::probe}));
    auto a = require(pool.acquire());
    const auto pid = require(a->backend_pid());
    const auto name = require(get_application_name(*a));
    require(set_application_name(*a, "changed"));
    require(a->execute("CREATE TEMP TABLE pool_private(i int)"));
    require(a->execute("SET client_encoding TO 'LATIN1'"));
    a.reset();
    auto b = require(pool.acquire());
    CHECK(require(b->backend_pid()) == pid && b->schema() == "pool schema");
    CHECK(require(get_application_name(*b)) == name);
    auto encoding = require(b->execute("SHOW client_encoding"));
    CHECK(require(read_value<std::string>(require(encoding.row(0)), 0)) == "UTF8");
    CHECK(!b->execute("SELECT * FROM pg_temp.pool_private"));
    {
        auto tx = require(b->begin_transaction());
        CHECK(!pool_reset(*b) && !pool_validate(*b) && tx.active());
        b.discard();
        CHECK(!pool.try_acquire());
        require(tx.rollback());
    }
    CHECK(pool.try_acquire());

    auto replaced = require(refql::make_pool(factory, {.validation = refql::pool_validation_policy::probe,
        .replacement = refql::pool_replacement_policy::replace_once}));
    auto failed = require(replaced.acquire());
    const auto victim = require(failed->backend_pid());
    failed.reset();
    parameter_list args;
    require(bind_value(args, 1, victim));
    auto killed = require(admin.execute("SELECT pg_terminate_backend($1, 5000)", args));
    CHECK(require(read_value<bool>(require(killed.row(0)), 0)));
    auto fresh = require(replaced.try_acquire());
    CHECK(require(fresh->backend_pid()) != victim);
}

void retirement(const connection_factory& factory)
{
    auto pool = require(refql::make_pool(factory));
    auto first = require(pool.acquire());
    const auto pid = require(first->backend_pid());
    auto stmt = require(first->prepare("SELECT 1"));
    auto other = require(first->prepare("SELECT 2"));
    first.reset();
    CHECK(!pool.try_acquire());
    auto waiter = std::async(std::launch::async, [&] {
        auto next = require(pool.acquire_for(5s));
        return require(next->backend_pid());
    });
    require(stmt.close());
    CHECK(pool.stats().retired == 1 && pool.stats().total == 1);
    CHECK(waiter.wait_for(5ms) == std::future_status::timeout);
    CHECK(require(other.execute()).row_count() == 1);
    require(other.close());
    CHECK(waiter.get() != pid);
    CHECK(pool.stats().retired == 0 && pool.stats().idle == 1);

    auto retired = require(pool.acquire());
    auto listener = require(listen(*retired, "pool_test"));
    retired.discard();
    CHECK(!pool.try_acquire());
    require(listener.close());
    CHECK(pool.try_acquire());
}

void shutdown_in_use(const connection_factory& factory)
{
    auto pool = require(refql::make_pool(factory, {.max_size = 2}));
    std::latch started{2}, finish{1};
    auto worker = [&] {
        return require(refql::with_transaction(pool, [&](connection& db) -> refql::result<int> {
            started.count_down();
            finish.wait();
            auto rows = require(db.execute("SELECT pg_backend_pid()"));
            return read_value<int>(require(rows.row(0)), 0);
        }));
    };
    auto first = std::async(std::launch::async, worker);
    auto second = std::async(std::launch::async, worker);
    started.wait();
    CHECK(pool.stats().leased == 2 && pool.stats().opens == 2);
    require(pool.shutdown());
    CHECK(pool.stats().closed && !pool.try_acquire());
    finish.count_down();
    CHECK(first.get() != second.get());
    CHECK(pool.stats().leased == 0 && pool.stats().total == 0);
}

int main()
{
    auto plain = test::open();
    connection_factory factory{std::getenv("REFQL_TEST_POSTGRES"), "pool schema"};
    test::scoped_pool(factory, transaction_options{.isolation = isolation_level::read_committed},
                      [](connection& session) {
        auto rows = require(session.execute("SELECT count(*)::int FROM pool_parent"));
        return require(read_value<int>(require(rows.row(0)), 0));
    });
    policies(plain, factory);
    retirement(factory);
    shutdown_in_use(factory);
    auto pool = require(refql::make_pool(factory, {.min_size = 1, .max_size = 2}));
    auto a = require(pool.acquire());
    auto b = require(pool.try_acquire());
    auto pid = require(a->backend_pid());
    CHECK(a->schema() == "pool schema" && require(b->backend_pid()) != pid);
    CHECK(require(plain.backend_pid()) != pid && !pool.try_acquire());
    auto rows = require(a->execute("SELECT 1"));
    auto waiter = std::async(std::launch::async, [&] {
        auto next = require(pool.acquire_for(5s));
        return require(next->backend_pid());
    });
    CHECK(waiter.wait_for(5ms) == std::future_status::timeout);
    a.reset();
    CHECK(waiter.get() == pid && rows.row_count() == 1);

    auto failed = require(pool.acquire());
    require(failed->execute("BEGIN"));
    CHECK(!failed->execute("SELECT 1/0"));
    failed.reset();
    auto fresh = require(pool.acquire());
    CHECK(require(fresh->backend_pid()) != pid);
    CHECK(require(fresh->transaction_status()) == transaction_state::idle);
    pid = require(fresh->backend_pid());
    auto stmt = require(fresh->prepare("SELECT 1"));
    fresh.reset();
    CHECK(!pool.try_acquire());
    CHECK(require(stmt.execute()).row_count() == 1);
    require(stmt.close());
    auto distinct = require(pool.try_acquire());
    CHECK(require(distinct->backend_pid()) != pid);

    auto invalid = refql::make_pool(connection_factory{open_options{.port = -1}});
    CHECK(invalid);
    auto failure = invalid->try_acquire();
    CHECK(!failure && failure.error().operation == "open");
}
