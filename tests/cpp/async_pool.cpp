#include <refql/async.hpp>

#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <latch>
#include <stdexcept>
#include <string_view>

using namespace std::chrono_literals;
namespace ra = refql::async;

#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::abort(); } } while (false)

namespace mock {

struct counts
{
    std::atomic<int> opens{}, closes{};
    std::thread::id caller = std::this_thread::get_id();
};

struct session
{
    struct owner
    {
        counts& calls;
        std::thread::id thread = std::this_thread::get_id();
        explicit owner(counts& calls) : calls(calls) { CHECK(thread != calls.caller); }
        ~owner() { CHECK(thread == std::this_thread::get_id()); ++calls.closes; }
    };
    std::unique_ptr<owner> state;
    int id;
    bool busy = false;

    refql::result<void> close()
    {
        state.reset();
        return {};
    }
};

refql::session_status inspect_session(const session& db) noexcept
{
    if (!db.state)
        return refql::session_status::closed;
    CHECK(db.state->thread == std::this_thread::get_id());
    return db.busy ? refql::session_status::busy : refql::session_status::idle;
}

struct factory
{
    counts& calls;
    int fail = 0;
    refql::result<session> operator()() const
    {
        auto id = ++calls.opens;
        if (id == fail)
            return refql::unexpected(refql::error{42, 42, "failed to open", "factory"});
        return session{std::make_unique<session::owner>(calls), id};
    }
};

refql::result<int> id(session& db)
{
    CHECK(db.state->thread == std::this_thread::get_id());
    return db.id;
}

} // namespace mock

using pool = ra::pool<mock::session>;
static_assert(std::movable<pool> && !std::copyable<pool>);
static_assert(std::same_as<decltype(std::declval<pool&>().submit(mock::id)), std::future<refql::result<int>>>);
template<class F> concept accepts = requires(const pool& p, F f) { p.submit(f); };
static_assert(!accepts<decltype([](mock::session&) { return 1; })>);
static_assert(!accepts<decltype([](mock::session& s) -> refql::result<mock::session*> { return &s; })>);
static_assert(!accepts<decltype([](mock::session& s) -> refql::result<mock::session> { return std::move(s); })>);
static_assert(!accepts<decltype([](mock::session&) -> refql::result<std::string_view> { return {}; })>);
static_assert(!accepts<decltype([](mock::session& s) -> refql::result<std::reference_wrapper<mock::session>> {
    return std::ref(s);
})>);

void expect(const auto& outcome, ra::errc code)
{
    CHECK(!outcome && ra::error_of(outcome.error()) == code);
}

void startup()
{
    mock::counts calls;
    expect(ra::make_pool(mock::factory{calls}, {.workers = 0}), ra::errc::invalid_options);
    expect(ra::make_pool(mock::factory{calls}, {.capacity = 0}), ra::errc::invalid_options);
    CHECK(!calls.opens);
    auto failed = ra::make_pool(mock::factory{calls, 2}, {.workers = 3});
    CHECK(!failed && failed.error().operation == "factory" && !ra::error_of(failed.error()));
    CHECK(calls.opens == 3 && calls.closes == 2);
    try {
        (void)ra::make_pool([]() -> refql::result<mock::session> { throw std::runtime_error("opening"); });
        CHECK(false);
    } catch (const std::runtime_error&) {}
    auto invalid = ra::make_pool([]() -> refql::result<mock::session> { return mock::session{}; });
    expect(invalid, ra::errc::invalid_session);
}

void submission()
{
    mock::counts calls;
    auto opened = ra::make_pool([factory = std::make_unique<mock::factory>(calls)] { return (*factory)(); });
    CHECK(opened && calls.opens == 1);
    auto worker = std::move(*opened);
    expect(opened->submit(mock::id).get(), ra::errc::empty_pool);
    auto value = worker.submit([payload = std::make_unique<int>(41)](mock::session& db) mutable
                               -> refql::result<std::unique_ptr<int>> {
        *payload += db.id;
        return std::move(payload);
    });
    CHECK(*value.get().value() == 42);
    auto failure = worker.submit([](mock::session&) -> refql::result<void> {
        return refql::unexpected(refql::error{7, 7, "callback failed", "callback"});
    }).get();
    CHECK(!failure && failure.error().code == 7 && failure.error().operation == "callback");
    auto thrown = worker.submit([](mock::session&) -> refql::result<int> { throw std::runtime_error("job"); });
    try {
        (void)thrown.get();
        CHECK(false);
    } catch (const std::runtime_error& e) { CHECK(std::string_view(e.what()) == "job"); }
    CHECK(worker.submit(mock::id).get().value() == 1);
}

void saturation_and_drain()
{
    mock::counts calls;
    std::latch started{1}, finish{1};
    std::atomic<int> progress{};
    std::future<refql::result<int>> last;
    {
        auto worker = ra::make_pool(mock::factory{calls}, {.capacity = 2}).value();
        auto running = worker.submit([&](auto&) -> refql::result<void> {
            started.count_down();
            finish.wait();
            ++progress;
            return {};
        });
        started.wait();
        CHECK(running.wait_for(0ms) == std::future_status::timeout);
        (void)worker.submit([&](auto&) -> refql::result<void> { CHECK(++progress == 2); return {}; });
        last = worker.submit([&](auto&) -> refql::result<int> { return ++progress; });
        auto full = worker.submit(mock::id);
        CHECK(full.wait_for(0ms) == std::future_status::ready);
        expect(full.get(), ra::errc::queue_full);
        finish.count_down();
    }
    CHECK(progress == 3 && last.get().value() == 3 && calls.closes == 1);
}

void concurrent()
{
    mock::counts calls;
    {
        auto workers = ra::make_pool(mock::factory{calls}, {.workers = 4, .capacity = 256}).value();
        CHECK(calls.opens == 4);
        std::barrier start{4};
        std::array<std::future<refql::result<int>>, 4> ids;
        for (auto& f : ids)
            f = workers.submit([&](auto& db) {
                start.arrive_and_wait();
                return mock::id(db);
            });
        unsigned mask = 0;
        for (auto& f : ids)
            mask |= 1U << f.get().value();
        CHECK(mask == 30);
        std::atomic<int> count{};
        std::array<std::jthread, 4> clients;
        for (auto& client : clients)
            client = std::jthread([&] {
                std::array<std::future<refql::result<void>>, 64> futures;
                for (auto& f : futures)
                    f = workers.submit([&](mock::session& db) -> refql::result<void> {
                        CHECK(mock::id(db));
                        ++count;
                        return {};
                    });
                for (auto& f : futures)
                    CHECK(f.get());
            });
        for (auto& client : clients)
            client.join();
        CHECK(count == 256);
    }
    CHECK(calls.closes == 4);
}

void release_from_worker()
{
    // The last pool owner may be a capture. Its worker cannot join itself.
    std::promise<int> closed;
    auto finished = closed.get_future();
    std::shared_ptr<mock::counts> calls(new mock::counts, [closed = std::move(closed)](mock::counts* value) mutable {
        auto n = value->closes.load();
        delete value;
        closed.set_value(n);
    });
    auto worker = std::make_shared<pool>(ra::make_pool([calls = std::move(calls)] {
        return mock::factory{*calls}();
    }).value());
    std::latch finish{1};
    auto running = worker->submit([&finish, owner = worker](auto&) mutable -> refql::result<void> {
        finish.wait();
        owner.reset();
        return {};
    });
    auto pending = worker->submit(mock::id);
    worker.reset();
    finish.count_down();
    CHECK(running.get() && pending.get().value() == 1);
    CHECK(finished.get() == 1);
}

void recovery()
{
    mock::counts calls;
    auto workers = ra::make_pool(mock::factory{calls, 2}).value();
    auto dirty = workers.submit([](auto& db) -> refql::result<void> { db.busy = true; return {}; });
    expect(dirty.get(), ra::errc::invalid_session);
    auto failed = workers.submit(mock::id).get();
    CHECK(!failed && failed.error().code == 42);
    CHECK(workers.submit(mock::id).get().value() == 3);
    auto error = workers.submit([](auto& db) -> refql::result<void> {
        db.busy = true;
        return refql::unexpected(refql::error{8, 8, "dirty", "callback"});
    }).get();
    CHECK(!error && error.error().code == 8);
    CHECK(workers.submit(mock::id).get().value() == 4);
}

int main()
{
    startup();
    submission();
    saturation_and_drain();
    concurrent();
    release_from_worker();
    recovery();
}
