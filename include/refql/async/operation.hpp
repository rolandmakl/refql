#ifndef REFQL_ASYNC_OPERATION_H
#define REFQL_ASYNC_OPERATION_H

#include <atomic>
#include <chrono>
#include <functional>
#include <coroutine>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>
#include <refql/error.hpp>

namespace refql::async {

using clock = std::chrono::steady_clock;
enum class backpressure { reject, wait };
enum class shutdown_policy { drain, cancel_pending, cancel_all };

struct submission_options
{
    backpressure admission = backpressure::reject;
    std::optional<clock::time_point> deadline{};
    std::stop_token stop{};
};

enum class errc {
    invalid_options, worker_start, empty_pool, queue_full, invalid_session,
    cancelled, deadline_exceeded, closed, read_pending, executor_stopped
};

[[nodiscard]] inline std::optional<errc> error_of(const error& e) noexcept
{
    if (auto* code = std::any_cast<errc>(&e.details))
        return *code;
    return std::nullopt;
}

struct inline_executor
{
    void operator()(std::function<void()> run) const { run(); }
};

namespace detail {

inline unexpected<error> failure(errc code, const char* message)
{
    return unexpected(error{-1, -1, message, "async", {}, code});
}

inline unexpected<error> interrupted(errc code)
{
    return failure(code, code == errc::deadline_exceeded ? "async deadline exceeded" : "async job cancelled");
}

struct cancellation
{
    virtual bool cancel() = 0;
    virtual ~cancellation() = default;
};

// Future readiness and coroutine registration can race. Only one consumer
// owns the future. Never resume application code under this mutex.
struct signal
{
    std::mutex mutex;
    std::function<void()> continuation;
    bool ready = false;

    bool suspend(std::function<void()> next)
    {
        std::lock_guard lock(mutex);
        if (ready)
            return false;
        continuation = std::move(next);
        return true;
    }

    void publish() noexcept
    {
        std::function<void()> next;
        {
            std::lock_guard lock(mutex);
            ready = true;
            next = std::exchange(continuation, {});
        }
        if (next)
            next();
    }
};

template<class T> struct completion;

} // namespace detail

/// A single consumer may get the result, extract the future, or await it.
template<class T>
class operation
{
    friend struct detail::completion<T>;
    std::future<result<T>> future_;
    std::shared_ptr<detail::signal> signal_;
    std::weak_ptr<detail::cancellation> cancellation_;

    operation(std::future<result<T>> future, std::shared_ptr<detail::signal> signal,
              std::weak_ptr<detail::cancellation> cancellation)
        : future_(std::move(future)), signal_(std::move(signal)), cancellation_(std::move(cancellation)) {}

    struct awaiter
    {
        std::future<result<T>> future;
        std::shared_ptr<detail::signal> signal;

        bool await_ready() const { return future.wait_for(clock::duration::zero()) == std::future_status::ready; }
        bool await_suspend(std::coroutine_handle<> caller) { return signal->suspend(caller); }
        result<T> await_resume() { return future.get(); }
    };

public:
    using value_type = T;
    operation() = default;
    [[nodiscard]] bool valid() const noexcept { return future_.valid(); }
    void wait() const { future_.wait(); }
    [[nodiscard]] auto wait_for(auto duration) const { return future_.wait_for(duration); }
    [[nodiscard]] auto wait_until(auto deadline) const { return future_.wait_until(deadline); }
    [[nodiscard]] result<T> get() { return future_.get(); }
    [[nodiscard]] std::future<result<T>> future() && { return std::move(future_); }

    bool cancel() const
    {
        auto target = cancellation_.lock();
        return target && target->cancel();
    }

    /// Consume the operation. The callback receives a ready future, including
    /// any exception. Its own failures are reported through the returned handle.
    template<class F, class Executor = inline_executor>
    [[nodiscard]] operation<void> on_complete(F fn, Executor executor = {}) &&;

    template<class F, class Executor = inline_executor>
    [[nodiscard]] operation<void> then(F fn, Executor executor = {}) &&
    {
        return std::move(*this).on_complete(
            [fn = std::move(fn)](std::future<result<T>> ready) mutable {
                std::invoke(std::move(fn), ready.get());
            }, std::move(executor));
    }

    auto operator co_await() && { return awaiter{std::move(future_), std::move(signal_)}; }
};

namespace detail {

template<class T>
struct completion
{
    std::promise<result<T>> promise;
    std::shared_ptr<signal> notification = std::make_shared<signal>();

    operation<T> consumer(std::weak_ptr<cancellation> target = {})
    {
        return operation<T>(promise.get_future(), notification, std::move(target));
    }

    void set_exception(std::exception_ptr exception) noexcept
    {
        promise.set_exception(std::move(exception));
        notification->publish();
    }

    void set_value(result<T>&& value) noexcept
    {
        try {
            promise.set_value(std::move(value));
        } catch (...) {
            promise.set_exception(std::current_exception());
        }
        notification->publish();
    }
};

} // namespace detail

template<class T>
template<class F, class Executor>
operation<void> operation<T>::on_complete(F fn, Executor executor) &&
{
    if (!valid())
        throw std::future_error(std::future_errc::no_state);
    struct callback
    {
        std::future<result<T>> input;
        F fn;
        detail::completion<void> done;
        std::atomic_flag invoked{};

        callback(std::future<result<T>> future, F f) : input(std::move(future)), fn(std::move(f)) {}
        ~callback()
        {
            // A dispatcher can discard queued work without invoking it. Wake
            // both future consumers and coroutine continuations in that case.
            if (!invoked.test())
                done.set_value(detail::failure(errc::executor_stopped, "executor discarded callback"));
        }
        void run() noexcept
        {
            if (invoked.test_and_set())
                return;
            try {
                std::invoke(std::move(fn), std::move(input));
                done.set_value({});
            } catch (...) {
                done.set_exception(std::current_exception());
            }
        }
    };
    auto state = std::make_shared<callback>(std::move(future_), std::move(fn));
    auto output = state->done.consumer(cancellation_);
    auto dispatch = [state, post = std::make_shared<Executor>(std::move(executor))]() noexcept {
        try {
            std::invoke(*post, std::function<void()>([state] { state->run(); }));
        } catch (...) {
            if (!state->invoked.test_and_set())
                state->done.set_exception(std::current_exception());
        }
    };
    auto signal = std::move(signal_);
    // The future can wake wait() before the publisher acquires the signal
    // mutex. An already-ready operation must dispatch on this thread.
    if (state->input.wait_for(clock::duration::zero()) == std::future_status::ready
        || !signal->suspend(dispatch))
        dispatch();
    return output;
}

/// Eager coroutine. Completion occurs after the body and its locals finish.
/// A task<void> returns a checked result<void> with co_return {}.
template<class T>
class task : public operation<T>
{
public:
    struct promise_type
    {
        detail::completion<T> completion;
        std::optional<result<T>> value;
        std::exception_ptr exception;

        // GCC PR 127320: the caller still accesses the frame after the
        // first suspension. Cleanup needs both final suspension and a
        // release from the returned task. Only the second arrival cleans up.
        std::atomic_flag released{};

        bool release() noexcept
        {
            return released.test_and_set(std::memory_order_acq_rel);
        }

        task get_return_object() { return task(completion.consumer(), this); }
        std::suspend_never initial_suspend() noexcept { return {}; }
        void return_value(result<T> answer) { value.emplace(std::move(answer)); }
        void unhandled_exception() noexcept { exception = std::current_exception(); }

        struct final_awaiter
        {
            bool await_ready() const noexcept { return false; }
            bool await_suspend(std::coroutine_handle<promise_type> frame) const noexcept
            {
                // If we arrive first, the task can destroy the suspended
                // frame immediately. Do not touch it after this exchange.
                return !frame.promise().release();
            }
            void await_resume() const noexcept {}
        };

        final_awaiter final_suspend() noexcept
        {
            if (exception)
                completion.set_exception(exception);
            else
                completion.set_value(std::move(*value));
            return {};
        }
    };

private:
    struct frame_deleter
    {
        void operator()(promise_type* promise) const noexcept
        {
            if (promise->release())
                std::coroutine_handle<promise_type>::from_promise(*promise).destroy();
        }
    };

    // Own one release, even across moves or when the caller drops the task.
    std::unique_ptr<promise_type, frame_deleter> guard_;

    task(operation<T> result, promise_type* promise) noexcept
        : operation<T>(std::move(result)), guard_(promise) {}

    operation<T>&& consume() noexcept
    {
        guard_.reset();
        return std::move(*this);
    }

public:
    [[nodiscard]] result<T> get() { return consume().get(); }
    [[nodiscard]] std::future<result<T>> future() && { return consume().future(); }
    auto operator co_await() && { return consume().operator co_await(); }

    template<class F, class Executor = inline_executor>
    [[nodiscard]] operation<void> on_complete(F fn, Executor executor = {}) &&
    {
        return consume().on_complete(std::move(fn), std::move(executor));
    }

    template<class F, class Executor = inline_executor>
    [[nodiscard]] operation<void> then(F fn, Executor executor = {}) &&
    {
        return consume().then(std::move(fn), std::move(executor));
    }
};

} // namespace refql::async

#endif // REFQL_ASYNC_OPERATION_H
