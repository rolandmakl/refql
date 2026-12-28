#include <refql/async.hpp>

#include <cstdlib>
#include <iostream>
#include <latch>
#include <stdexcept>

using namespace std::chrono_literals;
namespace ra = refql::async;
#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::abort(); } } while (false)

struct db
{
    bool dirty = false;
    refql::result<void> close() { return {}; }
};

refql::session_status inspect_session(const db& session) noexcept
{
    return session.dirty ? refql::session_status::busy : refql::session_status::idle;
}

auto open_pool(std::size_t count = 1)
{
    return ra::make_pool([] { return refql::result<db>{db{}}; }, {.workers = count}).value();
}

void callbacks()
{
    auto workers = open_pool();
    auto ready = workers.schedule([] { return std::make_unique<int>(21); });
    ready.wait();
    std::function<void()> pending;
    int seen = 0;
    auto done = std::move(ready).then([&seen, n = std::make_unique<int>(2)](auto value) {
        seen += *n * **value;
    }, [&](auto run) { pending = std::move(run); });
    CHECK(pending && seen == 0 && done.wait_for(0s) == std::future_status::timeout);
    pending();
    pending();
    CHECK(done.get() && seen == 42);

    std::latch release{1};
    auto op = workers.schedule([&] { release.wait(); return std::this_thread::get_id(); });
    auto completion = std::move(op).then([](auto id) {
        CHECK(*id == std::this_thread::get_id());
    });
    release.count_down();
    CHECK(completion.get());

    auto thrown = workers.schedule([] { throw std::runtime_error("job"); })
        .on_complete([](auto answer) {
            try { (void)answer.get(); CHECK(false); } catch (const std::runtime_error&) {}
        });
    CHECK(thrown.get());
    for (bool reject : {false, true}) {
        auto error = workers.schedule([] {}).then([](auto) { throw std::runtime_error("callback"); },
            [reject](auto run) {
                if (reject)
                    throw std::runtime_error("executor");
                run();
            });
        try { (void)error.get(); CHECK(false); }
        catch (const std::runtime_error& e) { CHECK(e.what() == std::string(reject ? "executor" : "callback")); }
    }
    auto dropped = workers.schedule([] {}).then([](auto) { CHECK(false); }, [](auto) {});
    CHECK(ra::error_of(dropped.get().error()) == ra::errc::executor_stopped);
    std::stop_source source;
    source.request_stop();
    CHECK(workers.schedule([] { CHECK(false); }, {.stop = source.get_token()}).then([](auto result) {
        CHECK(!result && ra::error_of(result.error()) == ra::errc::cancelled);
    }).get());
}

struct plan
{
    std::thread::id thread = std::this_thread::get_id();
    std::shared_ptr<std::promise<void>> closed;
    int value = 0;
    plan(std::shared_ptr<std::promise<void>> p) : closed(std::move(p)) {}
    plan(plan&&) = default;
    ~plan()
    {
        if (closed) {
            CHECK(thread == std::this_thread::get_id());
            closed->set_value();
        }
    }
    refql::result<int> execute(int n)
    {
        CHECK(thread == std::this_thread::get_id());
        return value += n;
    }
};

void affinity()
{
    auto workers = open_pool(3);
    auto closed = std::make_shared<std::promise<void>>();
    auto signal = closed->get_future();
    std::vector<ra::operation<int>> pending;
    {
        auto prepared = ra::prepare(workers, [closed](db&) -> refql::result<plan> { return plan(closed); }).get().value();
        for (int i = 0; i < 50; ++i)
            pending.push_back(prepared.execute(1));
    }
    int value = 0;
    for (auto& op : pending)
        CHECK(op.get().value() == ++value);
    CHECK(signal.wait_for(2s) == std::future_status::ready);
    auto single = open_pool();
    auto stale = ra::prepare(single, [](db&) -> refql::result<plan> { return plan(nullptr); }).get().value();
    CHECK(!single.schedule([](db& session) { session.dirty = true; }).get());
    CHECK(ra::error_of(stale.execute(1).get().error()) == ra::errc::invalid_session);
    CHECK(single.schedule([] { return 7; }).get().value() == 7);
}

struct cursor
{
    using row_type = int;
    int last;
    std::atomic<int>& count;
    std::latch& closed;
    refql::result<std::optional<int>> next()
    {
        int n = ++count;
        if (n == last)
            return std::nullopt;
        if (n == -last)
            return refql::unexpected(refql::error{42, 42, "step", "cursor"});
        return std::optional<int>{n};
    }
    refql::result<void> close() { closed.count_down(); return {}; }
};

ra::task<int> consume(ra::row_stream<int> rows)
{
    int sum = 0;
    for (;;) {
        auto row = co_await rows.next();
        CHECK(row);
        if (!*row)
            co_return sum;
        sum += **row;
    }
}

void streams()
{
    auto workers = open_pool();
    std::atomic<int> count{};
    std::latch closed{1}, release{1};
    auto rows = ra::stream_from(workers, [&](db&) -> refql::result<cursor> {
        release.wait();
        return cursor{101, count, closed};
    }, {.capacity = 1});
    auto first = rows.next();
    CHECK(ra::error_of(rows.next().get().error()) == ra::errc::read_pending);
    release.count_down();
    CHECK(first.get().value() == 1);
    CHECK(!closed.try_wait() && count <= 2);
    CHECK(consume(std::move(rows)).get().value() == 5049 && closed.try_wait());

    std::latch unused{1};
    count = 0;
    auto bad = ra::stream_from(workers, [&](db&) -> refql::result<cursor> { return cursor{-2, count, unused}; });
    CHECK(bad.next().get().value() == 1);
    CHECK(bad.next().get().error().code == 42);
    CHECK(!bad.next().get().value());
    auto open = [&](db&) -> refql::result<cursor> { return cursor{10000, count, unused}; };
    auto zero = ra::stream_from(workers, open, {.capacity = 0});
    CHECK(ra::error_of(zero.next().get().error()) == ra::errc::invalid_options);
    auto full = ra::stream_from(workers, open, {.capacity = 1});
    CHECK(full.next().get().value());
    CHECK(full.cancel());
    unused.wait();
    CHECK(workers.schedule([] {}).get());
    std::latch drained{1};
    auto outstanding = [&] {
        auto pool = open_pool();
        auto stream = ra::stream_from(pool, [&](db&) -> refql::result<cursor> {
            return cursor{10000, count, drained};
        }, {.capacity = 1});
        CHECK(stream.next().get().value());
        return stream;
    }();
    CHECK(drained.try_wait());
    auto end = outstanding.next().get();
    if (end)
        end = outstanding.next().get();
    CHECK(!end && ra::error_of(end.error()) == ra::errc::cancelled);
}

int main()
{
    callbacks();
    affinity();
    streams();
}
