#include <refql/async.hpp>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <latch>
#include <stdexcept>

using namespace std::chrono_literals;
namespace ra = refql::async;
#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::abort(); } } while (false)

struct db
{
    refql::result<void> close() { return {}; }
};

refql::session_status inspect_session(const db&) noexcept { return refql::session_status::idle; }

auto open_pool()
{
    return ra::make_pool([] { return refql::result<db>{db{}}; }, {.capacity = 1}).value();
}

using pool = ra::pool<db>;
static_assert(std::movable<ra::operation<int>> && !std::copyable<ra::operation<int>>);
static_assert(std::movable<ra::task<void>> && !std::copyable<ra::task<void>>);

void expect(const auto& result, ra::errc code)
{
    CHECK(!result && ra::error_of(result.error()) == code);
}

ra::task<int> plus_one(ra::operation<int> operation)
{
    auto answer = co_await std::move(operation);
    if (!answer)
        co_return refql::unexpected(answer.error());
    co_return *answer + 1;
}

ra::task<void> chain(pool& workers)
{
    auto value = co_await plus_one(workers.schedule([](db&) { return 41; }));
    CHECK(value && *value == 42);
    auto empty = co_await workers.schedule([](db&) {});
    CHECK(empty);
    co_return {};
}

void operations()
{
    auto workers = open_pool();
    CHECK(workers.schedule([] { return 12; }).get().value() == 12);
    CHECK(workers.schedule([](std::stop_token token) { return !token.stop_requested(); }).get().value());
    auto op = workers.schedule([n = std::make_unique<int>(21)](db&) mutable { return std::move(n); });
    auto moved = std::move(op);
    CHECK(!op.valid() && moved.valid());
    CHECK(*moved.get().value() == 21 && !moved.valid());
    auto ready = workers.schedule([](db&) { return 1; });
    ready.wait();
    CHECK(plus_one(std::move(ready)).get().value() == 2);
    for (int i = 0; i < 100; ++i)
        CHECK(chain(workers).get());
    auto failed = plus_one(workers.schedule([](db&) -> int { throw std::runtime_error("throw"); }));
    try {
        (void)failed.get();
        CHECK(false);
    } catch (const std::runtime_error&) {}
    auto checked = workers.schedule([](db&) -> refql::result<int> {
        return refql::unexpected(refql::error{42, 42, "failed", "test"});
    });
    CHECK(plus_one(std::move(checked)).get().error().code == 42);
}

void admission()
{
    auto workers = open_pool();
    std::latch started{1}, finish{1};
    auto running = workers.schedule([&](db&) { started.count_down(); finish.wait(); });
    started.wait();
    auto forbidden = [](db&) -> int { CHECK(false); return 42; };
    expect(workers.schedule(forbidden, {.admission = static_cast<ra::backpressure>(42)}).get(),
           ra::errc::invalid_options);
    auto waiting = workers.schedule(forbidden);
    expect(workers.schedule(forbidden).get(), ra::errc::queue_full);
    expect(workers.schedule(forbidden, {.admission = ra::backpressure::wait,
        .deadline = ra::clock::now() + 5ms}).get(), ra::errc::deadline_exceeded);
    CHECK(waiting.cancel() && !waiting.cancel());
    expect(waiting.get(), ra::errc::cancelled);
    auto timed = workers.schedule(forbidden, {.deadline = ra::clock::now() + 10ms});
    CHECK(timed.wait_for(2s) == std::future_status::ready);
    expect(timed.get(), ra::errc::deadline_exceeded);

    std::stop_source external;
    auto stopped = workers.submit([](db&) -> refql::result<void> { CHECK(false); return {}; },
                                  {.stop = external.get_token()});
    external.request_stop();
    expect(stopped.get(), ra::errc::cancelled);
    expect(workers.schedule(forbidden, {.stop = external.get_token()}).get(), ra::errc::cancelled);

    auto slot = workers.schedule(forbidden);
    auto producer = std::async(std::launch::async, [&] {
        return workers.schedule([](db&) { return 17; }, {.admission = ra::backpressure::wait});
    });
    CHECK(producer.wait_for(5ms) == std::future_status::timeout);
    CHECK(slot.cancel());
    CHECK(producer.wait_for(2s) == std::future_status::ready);
    auto next = producer.get();
    finish.count_down();
    CHECK(running.get() && next.get().value() == 17);
}

void cooperative()
{
    auto workers = open_pool();
    for (int mode = 0; mode != 3; ++mode) {
        std::latch started{1};
        std::stop_source external;
        ra::submission_options options;
        if (mode == 1)
            options.stop = external.get_token();
        if (mode == 2)
            options.deadline = ra::clock::now() + 100ms;
        auto work = workers.schedule([&](db&, std::stop_token stop) {
            started.count_down();
            std::latch stopped{1};
            std::stop_callback notify(stop, [&] { stopped.count_down(); });
            stopped.wait();
            return 7;
        }, options);
        started.wait();
        if (mode == 0)
            CHECK(work.cancel());
        if (mode == 1)
            external.request_stop();
        // A running callback reports its actual outcome even after a stop request.
        CHECK(work.wait_for(2s) == std::future_status::ready && work.get().value() == 7);
        CHECK(!work.cancel());
    }
}

void shutdown()
{
    for (auto policy : {ra::shutdown_policy::drain, ra::shutdown_policy::cancel_pending,
                        ra::shutdown_policy::cancel_all}) {
        auto workers = open_pool();
        std::latch started{1}, finish{1};
        auto active = workers.schedule([&](db&, std::stop_token token) {
            started.count_down();
            finish.wait();
            return token.stop_requested();
        });
        started.wait();
        auto pending = workers.schedule([](db&) { return 42; });
        auto blocked = std::async(std::launch::async, [&] {
            return workers.schedule([](db&) {}, {.admission = ra::backpressure::wait}).get();
        });
        CHECK(blocked.wait_for(5ms) == std::future_status::timeout);
        workers.shutdown(policy);
        workers.shutdown(policy);
        expect(blocked.get(), ra::errc::closed);
        expect(workers.schedule([](db&) {}).get(), ra::errc::closed);
        if (policy != ra::shutdown_policy::drain)
            expect(pending.get(), ra::errc::cancelled);
        finish.count_down();
        CHECK(active.get().value() == (policy == ra::shutdown_policy::cancel_all));
        if (policy == ra::shutdown_policy::drain)
            CHECK(pending.get().value() == 42);
    }
}

int main()
{
    operations();
    admission();
    cooperative();
    shutdown();
}
