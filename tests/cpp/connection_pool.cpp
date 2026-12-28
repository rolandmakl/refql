#include <refql/connection_pool.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <string_view>
#include <thread>
#include <cstdlib>
#include <future>
#include <iostream>
#include <latch>
#include <limits>
#include <stdexcept>

using namespace std::chrono_literals;
using refql::make_pool;
using refql::pool_errc;

#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::abort(); } } while (false)

namespace mock {

struct session
{
    std::shared_ptr<int> id;
    bool busy = false;

    refql::result<void> close()
    {
        id.reset();
        return {};
    }
};

refql::session_status inspect_session(const session& db) noexcept
{
    if (!db.id)
        return refql::session_status::closed;
    return db.busy ? refql::session_status::busy : refql::session_status::idle;
}

struct factory
{
    std::atomic<int>& count;
    refql::result<session> operator()() const { return session{std::make_shared<int>(++count)}; }
};

} // namespace mock

using pool = refql::connection_pool<mock::session>;
using lease = refql::connection_lease<mock::session>;
static_assert(std::movable<lease> && !std::copyable<lease>);
static_assert(std::movable<pool> && !std::copyable<pool>);
static_assert(refql::pool_factory<mock::factory>);

void expect(const auto& outcome, pool_errc code)
{
    CHECK(!outcome && refql::pool_error_of(outcome.error()) == code);
}

void lifetime()
{
    std::atomic<int> count{};
    mock::factory factory{count};
    expect(make_pool(factory, {.max_size = 0}), pool_errc::invalid_options);
    expect(make_pool(factory, {.min_size = 2, .max_size = 1}), pool_errc::invalid_options);
    expect(make_pool(factory, {.max_size = std::numeric_limits<std::size_t>::max()}), pool_errc::invalid_options);
    CHECK(count == 0);

    auto original = make_pool(factory, {.min_size = 1, .max_size = 2}).value();
    CHECK(count == 1);
    auto connections = std::move(original);
    expect(original.try_acquire(), pool_errc::empty_pool);
    CHECK(original.stats().closed);
    expect(original.shutdown(), pool_errc::empty_pool);
    {
        auto a = connections.acquire().value();
        auto first = &a.get();
        auto b = connections.try_acquire().value();
        CHECK(a && b && &*a != &*b && count == 2);
        expect(connections.try_acquire(), pool_errc::exhausted);
        b = std::move(a);
        CHECK(!a && b && first == b.operator->());
        auto other = connections.try_acquire().value();
        CHECK(count == 2 && *other->id == 2);
        other.reset();
        other.reset();
        CHECK(!other);
    }
    CHECK(count == 2);
    auto a = connections.acquire().value();
    auto b = connections.acquire().value();
    expect(connections.try_acquire(), pool_errc::exhausted);
    a->busy = true;
    a.reset();
    b.discard();
    b.discard();
    auto replacement = connections.acquire().value();
    CHECK(count == 3 && *replacement->id == 3);
    CHECK(replacement->close());
    replacement.reset();
    CHECK(connections.acquire() && count == 4);

    auto survivor = make_pool(factory).value().acquire().value();
    std::weak_ptr<int> alive = survivor->id;
    CHECK(!alive.expired());
    survivor.reset();
    CHECK(alive.expired());
}

void opening()
{
    std::weak_ptr<int> first;
    int attempts = 0;
    auto fail_second = [&]() -> refql::result<mock::session> {
        if (++attempts == 2)
            return refql::unexpected(refql::error{42, 42, "failed", "factory"});
        auto id = std::make_shared<int>(attempts);
        first = id;
        return mock::session{id};
    };
    auto failed = make_pool(fail_second, {.min_size = 3, .max_size = 3});
    CHECK(!failed && failed.error().code == 42 && !refql::pool_error_of(failed.error()));
    CHECK(attempts == 2 && first.expired());

    attempts = 1;
    auto connections = make_pool(fail_second).value();
    CHECK(attempts == 1);
    auto failure = connections.try_acquire();
    CHECK(!failure && failure.error().operation == "factory" && attempts == 2);
    CHECK(connections.try_acquire() && attempts == 3);

    auto throwing = make_pool([attempt = std::make_unique<int>(0)]() -> refql::result<mock::session> {
        if (++*attempt == 1)
            throw std::runtime_error("opening failed");
        return mock::session{std::make_shared<int>(*attempt)};
    }).value();
    try {
        (void)throwing.acquire();
        CHECK(false);
    } catch (const std::runtime_error&) {}
    CHECK(throwing.try_acquire());

    auto invalid = make_pool([] { return refql::result<mock::session>{mock::session{}}; }).value();
    expect(invalid.try_acquire(), pool_errc::invalid_session);
    expect(invalid.try_acquire(), pool_errc::invalid_session);
}

void waiting()
{
    std::atomic<int> count{};
    auto connections = make_pool(mock::factory{count}).value();
    std::stop_source cancelled;
    cancelled.request_stop();
    expect(connections.acquire(cancelled.get_token()), pool_errc::cancelled);
    expect(connections.acquire_for(-1ms), pool_errc::invalid_options);
    CHECK(count == 0);
    auto held = connections.acquire_for(0ms).value();
    expect(connections.acquire_for(0ms), pool_errc::timeout);
    expect(connections.acquire_until(pool::clock::now()), pool_errc::timeout);
    auto before = pool::clock::now();
    expect(connections.acquire_for(3ms), pool_errc::timeout);
    CHECK(pool::clock::now() >= before + 3ms);

    for (bool timed : {false, true}) {
        std::stop_source source;
        std::latch started{1};
        auto waiter = std::async(std::launch::async, [&] {
            started.count_down();
            return timed ? connections.acquire_for(1h, source.get_token())
                         : connections.acquire(source.get_token());
        });
        started.wait();
        CHECK(waiter.wait_for(5ms) == std::future_status::timeout);
        source.request_stop();
        expect(waiter.get(), pool_errc::cancelled);
    }
    auto waiter = std::async(std::launch::async, [&] { return connections.acquire_for(5s); });
    CHECK(waiter.wait_for(5ms) == std::future_status::timeout);
    held.reset();
    auto woken = waiter.get().value();
    CHECK(count == 1 && *woken->id == 1);
    auto stats = connections.stats();
    CHECK(stats.timeouts == 3 && stats.cancellations == 3);
    CHECK(stats.acquisitions == 2 && stats.reuses == 1 && stats.waiting == 0);
    woken.reset();
    CHECK(connections.acquire_for(std::chrono::hours::max()));
}

void concurrent_open()
{
    std::latch started{1}, finish{1};
    std::atomic<int> count{};
    auto connections = make_pool([&]() -> refql::result<mock::session> {
        const int id = ++count;
        if (id == 2) {
            started.count_down();
            finish.wait();
        }
        return mock::session{std::make_shared<int>(id)};
    }, {.max_size = 2}).value();
    auto first = connections.acquire().value();
    auto slow = std::async(std::launch::async, [&] { return connections.acquire(); });
    started.wait();
    expect(connections.try_acquire(), pool_errc::exhausted);
    first.reset();
    auto reused = connections.try_acquire().value();
    CHECK(*reused->id == 1 && count == 2);
    finish.count_down();
    CHECK(*slow.get().value()->id == 2);
}

void failed_open_wakes_waiter()
{
    std::latch started{1}, finish{1};
    std::atomic<int> attempts{};
    auto connections = make_pool([&]() -> refql::result<mock::session> {
        if (++attempts == 1) {
            started.count_down();
            finish.wait();
            return refql::unexpected(refql::error{42, 42, "failed", "factory"});
        }
        return mock::session{std::make_shared<int>(2)};
    }).value();
    auto first = std::async(std::launch::async, [&] { return connections.acquire(); });
    started.wait();
    auto waiter = std::async(std::launch::async, [&] { return connections.acquire(); });
    CHECK(waiter.wait_for(5ms) == std::future_status::timeout);
    finish.count_down();
    CHECK(!first.get());
    CHECK(waiter.get() && attempts == 2);
}

namespace policies {

struct counters
{
    int opened = 0, reset = 0, validated = 0;
    bool fail_reset = false, fail_validation = false;
};

struct session
{
    counters& calls;
    refql::result<void> close() { return {}; }
};

refql::session_status inspect_session(const session&) noexcept { return refql::session_status::idle; }

refql::result<void> pool_reset(session& db)
{
    ++db.calls.reset;
    if (db.calls.fail_reset)
        return refql::unexpected(refql::error{43, 43, "reset failed", "reset"});
    return {};
}

refql::result<void> pool_validate(session& db)
{
    ++db.calls.validated;
    if (db.calls.fail_validation)
        return refql::unexpected(refql::error{44, 44, "probe failed", "probe"});
    return {};
}

void check()
{
    using enum refql::pool_reset_policy;
    using refql::pool_validation_policy;
    using refql::pool_replacement_policy;
    std::atomic<int> count{};
    expect(make_pool(mock::factory{count}, {.reset = backend}), pool_errc::invalid_options);
    expect(make_pool(mock::factory{count}, {.validation = pool_validation_policy::probe}), pool_errc::invalid_options);
    expect(make_pool(mock::factory{count}, {.reset = static_cast<refql::pool_reset_policy>(99)}),
           pool_errc::invalid_options);

    counters calls;
    auto factory = [&]() -> refql::result<session> {
        ++calls.opened;
        return session{calls};
    };
    {
        auto connections = make_pool(factory).value();
        CHECK(connections.acquire());
        CHECK(connections.acquire());
        CHECK(calls.opened == 1 && calls.reset == 0 && calls.validated == 0);
    }
    {
        calls = {};
        auto connections = make_pool(factory, {.reset = discard}).value();
        CHECK(connections.acquire());
        CHECK(connections.acquire());
        CHECK(calls.opened == 2 && calls.reset == 0);
    }
    {
        calls = {};
        auto connections = make_pool(factory, {.min_size = 1, .reset = backend,
            .validation = pool_validation_policy::probe}).value();
        CHECK(calls.opened == 1 && calls.validated == 0);
        CHECK(connections.acquire());
        CHECK(calls.reset == 0 && calls.validated == 1);
        CHECK(connections.acquire());
        CHECK(calls.reset == 1 && calls.validated == 2);
        calls.fail_reset = true;
        auto failed = connections.try_acquire();
        CHECK(!failed && failed.error().code == 43 && calls.opened == 1 && calls.validated == 2);
        CHECK(connections.try_acquire());
        CHECK(calls.opened == 2 && calls.validated == 3);
    }
    {
        calls = {};
        auto connections = make_pool(factory, {.reset = backend, .validation = pool_validation_policy::probe,
            .replacement = pool_replacement_policy::replace_once}).value();
        CHECK(connections.acquire());
        calls.fail_reset = true;
        CHECK(connections.acquire());
        CHECK(calls.opened == 2 && calls.reset == 1 && calls.validated == 2);
        calls.fail_reset = false;
        calls.fail_validation = true;
        auto failed = connections.acquire();
        CHECK(!failed && failed.error().code == 44 && calls.opened == 3 && calls.validated == 4);
        calls.fail_validation = false;
        CHECK(connections.try_acquire() && calls.opened == 4);
    }
    {
        calls = {};
        auto connections = make_pool(factory, {.min_size = 1, .validation = pool_validation_policy::probe,
            .replacement = pool_replacement_policy::replace_once}).value();
        calls.fail_validation = true;
        CHECK(!connections.try_acquire() && calls.opened == 2 && calls.validated == 2);
        // No idle session remains. Failure on a fresh open never loops.
        CHECK(!connections.try_acquire() && calls.opened == 3 && calls.validated == 3);
    }
}

} // namespace policies

template<class F>
concept accepts_callback = requires(const pool& p, F f) { refql::with_connection(p, f); };

static_assert(!accepts_callback<decltype([](mock::session&) { return 1; })>);
static_assert(!accepts_callback<decltype([](mock::session& s) -> refql::result<mock::session*> { return &s; })>);
static_assert(!accepts_callback<decltype([](mock::session&) -> refql::result<std::string_view> { return {}; })>);

void shutdown_waiters()
{
    std::atomic<int> count{};
    auto connections = make_pool(mock::factory{count}, {.min_size = 1}).value();
    auto initial = connections.stats();
    CHECK(initial.total == 1 && initial.max_size == 1 && initial.opens == 1 && initial.idle == 1);
    auto held = connections.acquire().value();
    CHECK(connections.stats().leased == 1);
    std::array<std::future<refql::result<lease>>, 4> waiting;
    for (auto& f : waiting)
        f = std::async(std::launch::async, [&] { return connections.acquire_for(10s); });
    auto deadline = pool::clock::now() + 5s;
    while (connections.stats().waiting != waiting.size()) {
        CHECK(pool::clock::now() < deadline);
        std::this_thread::yield();
    }
    CHECK(connections.shutdown() && connections.shutdown());
    for (auto& f : waiting)
        expect(f.get(), pool_errc::closed);
    auto stopped = connections.stats();
    CHECK(stopped.closed && stopped.waits == 4 && stopped.waiting == 0);
    CHECK(stopped.leased == 1 && stopped.total == 1 && *held->id == 1);
    expect(connections.try_acquire(), pool_errc::closed);
    expect(connections.acquire(), pool_errc::closed);
    bool called = false;
    expect(refql::with_connection(connections, [&](auto&) -> refql::result<void> {
        called = true;
        return {};
    }), pool_errc::closed);
    CHECK(!called);
    held.reset();
    CHECK(connections.stats().total == 0 && connections.stats().discards == 1);
}

void shutdown_open()
{
    std::latch started{1}, finish{1};
    auto connections = make_pool([&]() -> refql::result<mock::session> {
        started.count_down();
        finish.wait();
        return mock::session{std::make_shared<int>(1)};
    }).value();
    auto opener = std::async(std::launch::async, [&] { return connections.acquire(); });
    started.wait();
    CHECK(connections.stats().pending == 1);
    CHECK(connections.shutdown());
    finish.count_down();
    expect(opener.get(), pool_errc::closed);
    auto stats = connections.stats();
    CHECK(stats.total == 0 && stats.pending == 0 && stats.acquisitions == 0);
}

void contention()
{
    std::atomic<int> count{};
    auto connections = make_pool(mock::factory{count}, {.max_size = 3}).value();
    std::array<std::atomic<bool>, 3> occupied{};
    std::barrier start{8};
    std::array<std::jthread, 8> workers;
    for (auto& worker : workers)
        worker = std::jthread([&] {
            start.arrive_and_wait();
            for (int i = 0; i < 250; ++i) {
                auto out = refql::with_connection(connections, [&](mock::session& db) -> refql::result<void> {
                    auto& active = occupied.at(*db.id - 1);
                    CHECK(!active.exchange(true));
                    auto s = connections.stats();
                    CHECK(s.total <= 3 && s.leased && s.idle + s.leased + s.pending + s.retired == s.total);
                    std::this_thread::yield();
                    CHECK(active.exchange(false));
                    return {};
                });
                CHECK(out);
            }
        });
    for (auto& worker : workers)
        worker.join();
    auto stats = connections.stats();
    CHECK(stats.acquisitions == 2000 && stats.idle == stats.total && stats.opens == stats.total);
    CHECK(stats.reuses + stats.opens == stats.acquisitions);
    CHECK(connections.shutdown() && connections.stats().total == 0);
}

int main()
{
    lifetime();
    opening();
    waiting();
    concurrent_open();
    failed_open_wakes_waiter();
    policies::check();
    shutdown_waiters();
    shutdown_open();
    contention();
}
