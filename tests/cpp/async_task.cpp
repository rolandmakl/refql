#include <refql/async/operation.hpp>

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <semaphore>
#include <stdexcept>
#include <thread>

namespace ra = refql::async;
#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::abort(); } } while (false)

// A by-value parameter lives in the frame past the end of the body.
struct marker
{
    std::atomic<int>& count;
    ~marker() { ++count; }
};

using token = std::unique_ptr<marker>;

token track(std::atomic<int>& count)
{
    return std::make_unique<marker>(count);
}

ra::task<int> immediate(token, bool& ran)
{
    ran = true;
    co_return 42;
}

ra::task<void> fail(token)
{
    throw std::runtime_error("task failed");
    co_return {};
}

ra::task<int> pending(token, ra::operation<int> input, bool& started, bool& finished)
{
    started = true;
    auto answer = co_await std::move(input);
    finished = true;
    co_return answer;
}

void completion_first()
{
    std::atomic<int> destroyed{};
    bool ran = false;
    auto first = immediate(track(destroyed), ran);
    CHECK(ran && first.valid());
    first.wait();
    CHECK(destroyed == 0);
    auto moved = std::move(first);
    CHECK(!first.valid() && destroyed == 0);
    CHECK(moved.get().value() == 42 && destroyed == 1);

    auto a = immediate(track(destroyed), ran);
    auto b = immediate(track(destroyed), ran);
    a = std::move(b);
    CHECK(!b.valid() && destroyed == 2);
    auto future = std::move(a).future();
    CHECK(destroyed == 3 && future.get().value() == 42);

    auto callback = immediate(track(destroyed), ran);
    auto done = std::move(callback).then([](auto value) { CHECK(value.value() == 42); });
    CHECK(done.get() && destroyed == 4);

    auto failed = fail(track(destroyed));
    try {
        (void)failed.get();
        CHECK(false);
    } catch (const std::runtime_error&) {}
    CHECK(destroyed == 5);
    { auto discarded = immediate(track(destroyed), ran); }
    CHECK(destroyed == 6);
}

void worker_completion()
{
    std::atomic<int> destroyed{};
    bool started = false, finished = false;
    ra::detail::completion<int> first;
    auto task = pending(track(destroyed), first.consumer(), started, finished);
    CHECK(started && !finished);
    std::jthread([&] { first.set_value(7); }).join();
    CHECK(finished && destroyed == 0);
    CHECK(task.get().value() == 7 && destroyed == 1);

    // Drop the only consumer before allowing the worker to resume.
    started = finished = false;
    ra::detail::completion<int> second;
    pending(track(destroyed), second.consumer(), started, finished);
    CHECK(started && !finished && destroyed == 1);
    std::jthread([&] { second.set_value(8); }).join();
    CHECK(finished && destroyed == 2);

    started = finished = false;
    ra::detail::completion<int> third;
    auto next = pending(track(destroyed), third.consumer(), started, finished);
    auto done = std::move(next).on_complete([](auto ready) { CHECK(ready.get().value() == 9); });
    std::jthread([&] { third.set_value(9); }).join();
    CHECK(done.get() && finished && destroyed == 3);
}

// Publish from await_suspend itself. The worker may finish before the
// original coroutine call has returned (GCC PR 127320). No sleeps or pool
// scheduling are needed to exercise this under ThreadSanitizer.
struct handoff
{
    std::binary_semaphore ready{0}, done{0};
    std::coroutine_handle<> next;

    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> caller) noexcept
    {
        next = caller;
        ready.release();
    }
    void await_resume() const noexcept {}
};

ra::task<int> transfer(token, handoff& worker)
{
    co_await worker;
    co_return 41;
}

ra::task<int> nested(token outer, token inner, handoff& worker)
{
    auto result = co_await transfer(std::move(inner), worker);
    CHECK(outer);
    co_return result.value() + 1;
}

void race_startup()
{
    constexpr int iterations = 20000;
    std::atomic<int> destroyed{};
    handoff worker;
    std::jthread thread([&] {
        for (int i = 0; i < iterations; ++i) {
            worker.ready.acquire();
            worker.next.resume();
            worker.done.release();
        }
    });
    for (int i = 0; i < iterations; ++i) {
        {
            auto result = nested(track(destroyed), track(destroyed), worker);
            if (i % 2 == 0)
                CHECK(result.get().value() == 42);
        }
        worker.done.acquire();
        CHECK(destroyed == 2 * (i + 1));
    }
}

int main()
{
    completion_first();
    worker_completion();
    race_startup();
}
