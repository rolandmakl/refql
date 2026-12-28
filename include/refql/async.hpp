#ifndef REFQL_ASYNC_H
#define REFQL_ASYNC_H

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <refql/async/operation.hpp>
#include <refql/connection_pool.hpp>
#include <refql/detail/record_source.hpp>

namespace refql::async {

struct pool_options
{
    std::size_t workers = 1;
    std::size_t capacity = 128; // Waiting jobs, excluding callbacks already running.
};

namespace detail {

// Direct driver handles and borrowed row data must stay on the worker.
// As with scoped work, user-defined records must own their contents.
template<class C, class T>
inline constexpr bool transferable = refql::detail::scoped_result<result<T>, C>
    && std::same_as<T, std::unwrap_reference_t<T>>
    && !requires(T& cursor) { typename T::row_type; cursor.next(); }
    && !requires(C& db) { { db.prepare("") } -> std::same_as<result<T>>; }
    && !requires(C& db) { { db.begin_transaction() } -> std::same_as<result<T>>; }
    && !requires(const T& row, refql::detail::record_source& source) {
        change_record_source(row, source);
    };

template<class C, class T>
inline constexpr bool transferable<C, std::optional<T>> = transferable<C, T>;

template<class C, class T, class A>
inline constexpr bool transferable<C, std::vector<T, A>> = transferable<C, T>;

template<class C, class F>
    requires (std::invocable<F, C&> || std::invocable<F, C&, std::stop_token>
              || std::invocable<F> || std::invocable<F, std::stop_token>)
decltype(auto) invoke(F&& fn, C& db, std::stop_token token)
{
    if constexpr (std::invocable<F, C&>)
        return std::invoke(std::forward<F>(fn), db);
    else if constexpr (std::invocable<F, C&, std::stop_token>)
        return std::invoke(std::forward<F>(fn), db, token);
    else if constexpr (std::invocable<F>)
        return std::invoke(std::forward<F>(fn));
    else
        return std::invoke(std::forward<F>(fn), token);
}

template<class C>
struct session
{
    const std::function<result<C>()>& open;
    std::optional<C> db;
    std::size_t index;
    struct entry
    {
        std::weak_ptr<void> owner;
        std::shared_ptr<void> plan;
    };
    std::vector<entry> plans{};
    std::pair<long, std::size_t> resources{};

    void snapshot()
    {
        if constexpr (requires { session_resources(*db); })
            resources = session_resources(*db);
    }

    bool reusable() const
    {
        if (plans.empty())
            return pool_reusable(*db);
        if constexpr (requires { session_resources(*db); }) {
            auto status = inspect_session(*db);
            return (status == session_status::outstanding_resource || status == session_status::idle)
                && resources.first >= 0 && resources == session_resources(*db);
        }
        return pool_reusable(*db);
    }

    void reap()
    {
        if (std::erase_if(plans, [](const entry& e) { return e.owner.expired(); }) && db)
            snapshot();
    }

    void discard()
    {
        plans.clear();
        db.reset();
    }


    result<void> ensure_open()
    {
        if (db)
            return {};
        auto fresh = open();
        if (!fresh)
            return unexpected(std::move(fresh.error()));
        if (!pool_reusable(*fresh))
            return failure(errc::invalid_session, "factory returned a non-idle session");
        db.emplace(std::move(*fresh));
        return {};
    }
};

// Only internal jobs can access worker-local state.
template<class F> struct local_action { F fn; };

template<class C, class F>
auto invoke_job(F&& fn, session<C>& worker, std::stop_token stop)
    -> decltype(detail::invoke(std::forward<F>(fn), *worker.db, stop))
{
    return detail::invoke(std::forward<F>(fn), *worker.db, stop);
}

template<class C, class F>
decltype(auto) invoke_job(local_action<F>&& action, session<C>& worker, std::stop_token stop)
{
    return std::invoke(std::move(action.fn), worker, stop);
}

template<class F, class C>
using outcome = decltype(detail::invoke_job(std::declval<std::decay_t<F>>(), std::declval<session<C>&>(), std::stop_token{}));

template<class R> struct normalize { using type = result<R>; };
template<class T> struct normalize<result<T>> { using type = result<T>; };

template<class F, class C>
using checked = typename normalize<outcome<F, C>>::type;

template<class F, class C>
concept callable = std::constructible_from<std::decay_t<F>, F>
    && requires { typename checked<F, C>; }
    && (!std::is_reference_v<outcome<F, C>>)
    && transferable<C, typename checked<F, C>::value_type>;

template<class F, class C>
concept callback = callable<F, C> && std::same_as<outcome<F, C>, checked<F, C>>;

template<class C> struct queue;
struct pool_access;

template<class C>
struct job : cancellation
{
    std::weak_ptr<queue<C>> owner;
    std::optional<std::size_t> affinity;
    std::optional<clock::time_point> deadline;
    std::stop_source stop;
    std::optional<std::stop_callback<std::function<void()>>> external;
    std::atomic<bool> done = false;
    bool stopping = false; // Protected by the queue mutex.
    errc reason = errc::cancelled; // Published by request_stop().

    bool cancel() override;
    virtual void reject(errc) = 0;
    virtual void run(session<C>&) noexcept = 0;
};

template<class C, class F>
struct work_item final : job<C>
{
    using answer = checked<F, C>;
    std::decay_t<F> fn;
    completion<typename answer::value_type> output;

    explicit work_item(F&& callback) : fn(std::forward<F>(callback)) {}

    void reject(errc code) override
    {
        this->done = true;
        output.set_value(interrupted(code));
    }

    answer call(session<C>& worker)
    {
        if constexpr (std::is_void_v<outcome<F, C>>) {
            detail::invoke_job(std::move(fn), worker, this->stop.get_token());
            return {};
        } else {
            return detail::invoke_job(std::move(fn), worker, this->stop.get_token());
        }
    }

    void run(session<C>& worker) noexcept override
    {
        try {
            auto ready = worker.ensure_open();
            if (!ready) {
                this->done = true;
                output.set_value(unexpected(std::move(ready.error())));
                return;
            }
            if (this->stop.stop_requested())
                return reject(this->reason);
            if (this->deadline && clock::now() >= *this->deadline)
                return reject(errc::deadline_exceeded);
            auto value = call(worker);
            this->done = true;
            if (!worker.reusable()) {
                worker.discard();
                if (value) {
                    output.set_value(failure(errc::invalid_session, "callback left a non-idle session"));
                    return;
                }
            }
            // Never replace a completed write with a late cancellation.
            output.set_value(std::move(value));
        } catch (...) {
            this->done = true;
            if (worker.db && !worker.reusable())
                worker.discard();
            output.set_exception(std::current_exception());
        }
    }
};

template<class C>
struct queue
{
    using item = std::shared_ptr<job<C>>;
    const std::size_t capacity;
    const std::function<result<C>()> open;
    std::mutex mutex;
    std::condition_variable_any available, room;
    std::condition_variable changed;
    std::deque<item> jobs;
    std::vector<item> active;
    bool closed = false;
    std::stop_source closing;
    std::vector<bool> reap;

    void release(std::size_t index)
    {
        {
            std::lock_guard lock(mutex);
            reap[index] = true;
        }
        available.notify_all();
    }

    template<class Factory>
    queue(pool_options options, Factory factory)
        : capacity(options.capacity),
          open([fn = std::make_shared<const Factory>(std::move(factory))] { return std::invoke(*fn); }),
          active(options.workers), reap(options.workers) {}

    result<void> push(const item& next, const submission_options& options)
    {
        if (options.admission != backpressure::wait && options.admission != backpressure::reject)
            return failure(errc::invalid_options, "invalid async admission policy");
        std::unique_lock lock(mutex);
        auto ready = [&] { return closed || jobs.size() < capacity; };
        if (options.admission == backpressure::wait && !ready()) {
            if (options.deadline)
                room.wait_until(lock, options.stop, *options.deadline, ready);
            else
                room.wait(lock, options.stop, ready);
        }
        if (closed)
            return failure(errc::closed, "async pool is closed");
        if (options.stop.stop_requested())
            return interrupted(errc::cancelled);
        if (options.deadline && clock::now() >= *options.deadline)
            return interrupted(errc::deadline_exceeded);
        if (!ready())
            return failure(errc::queue_full, "async queue is full");
        jobs.push_back(next);
        lock.unlock();
        if (next->affinity)
            available.notify_all();
        else
            available.notify_one();
        if (next->deadline)
            changed.notify_one();
        return {};
    }

    bool cancel(job<C>* target, errc reason)
    {
        std::unique_lock lock(mutex);
        if (target->stopping || target->done)
            return false;
        auto matches = [target](const item& value) { return value.get() == target; };
        auto pos = std::find_if(jobs.begin(), jobs.end(), matches);
        const bool queued = pos != jobs.end();
        if (queued)
            jobs.erase(pos);
        else if (std::none_of(active.begin(), active.end(), matches))
            return false;
        target->stopping = true;
        target->reason = reason;
        lock.unlock();
        changed.notify_one();
        if (queued) {
            room.notify_all();
            target->reject(reason);
        } else {
            target->stop.request_stop();
        }
        return true;
    }

    void shutdown(shutdown_policy policy)
    {
        std::deque<item> pending;
        std::vector<item> running;
        {
            std::lock_guard lock(mutex);
            closed = true;
            if (policy != shutdown_policy::drain)
                pending.swap(jobs);
            if (policy == shutdown_policy::cancel_all)
                running = active;
        }
        closing.request_stop();
        room.notify_all();
        available.notify_all();
        changed.notify_one();
        for (auto& next : pending)
            next->reject(errc::cancelled);
        for (auto& next : running)
            if (next)
                cancel(next.get(), errc::cancelled);
    }

    // One lazily started deadline thread per pool. Hold the queue mutex only
    // while locating a deadline. Stop callbacks and coroutine resumes may reenter.
    void monitor()
    {
        std::unique_lock lock(mutex);
        for (;;) {
            item first;
            auto inspect = [&](const item& next) {
                if (next && next->deadline && !next->stopping && !next->done
                    && (!first || *next->deadline < *first->deadline))
                    first = next;
            };
            for (const auto& next : jobs)
                inspect(next);
            for (const auto& next : active)
                inspect(next);
            if (!first) {
                if (closed && jobs.empty() && std::none_of(active.begin(), active.end(),
                    [](const item& next) { return bool(next); }))
                    return;
                changed.wait(lock);
            } else if (clock::now() < *first->deadline) {
                auto deadline = *first->deadline;
                first.reset();
                changed.wait_until(lock, deadline);
            } else {
                lock.unlock();
                cancel(first.get(), errc::deadline_exceeded);
                first.reset();
                lock.lock();
            }
        }
    }

    void serve(std::size_t index, std::stop_token stop, std::promise<result<void>> started)
    {
        session<C> worker{open, {}, index};
        try {
            auto ready = worker.ensure_open();
            if (!ready) {
                started.set_value(unexpected(std::move(ready.error())));
                return;
            }
            started.set_value({});
        } catch (...) {
            started.set_exception(std::current_exception());
            return;
        }

        for (;;) {
            std::unique_lock lock(mutex);
            auto eligible = [&] {
                return std::find_if(jobs.begin(), jobs.end(), [index](const item& next) {
                    return !next->affinity || *next->affinity == index;
                });
            };
            available.wait(lock, stop, [&] { return closed || reap[index] || eligible() != jobs.end(); });
            if (reap[index]) {
                reap[index] = false;
                lock.unlock();
                worker.reap();
                continue;
            }
            auto pos = eligible();
            if (pos == jobs.end())
                return;
            auto next = std::move(*pos);
            jobs.erase(pos);
            active[index] = next;
            lock.unlock();
            room.notify_all();
            next->run(worker);
            lock.lock();
            active[index].reset();
            lock.unlock();
            changed.notify_one();
        }
    }
};

template<class C>
bool job<C>::cancel()
{
    auto q = owner.lock();
    return q && q->cancel(this, errc::cancelled);
}

template<class C>
struct workers
{
    std::shared_ptr<queue<C>> work;
    std::once_flag monitor_started;
    std::jthread timer;
    std::vector<std::jthread> threads;

    void ensure_monitor()
    {
        std::call_once(monitor_started, [&] {
            timer = std::jthread([q = work] { q->monitor(); });
        });
    }

    template<class Factory>
    workers(pool_options options, Factory factory)
        : work(std::make_shared<queue<C>>(options, std::move(factory))) {}

    ~workers()
    {
        {
            std::lock_guard lock(work->mutex);
            work->closed = true;
        }
        work->closing.request_stop();
        work->available.notify_all();
        work->room.notify_all();
        work->changed.notify_one();
        // Keep the monitor alive during draining. If the last owner is a
        // callback, the worker and monitor retain their own queue references.
        const auto self = std::this_thread::get_id();
        bool on_worker = false;
        for (auto& thread : threads)
            if (thread.get_id() == self) {
                on_worker = true;
                thread.detach();
            }
        if (timer.joinable() && (on_worker || timer.get_id() == self))
            timer.detach();
    }

    result<void> start(std::size_t count)
    {
        std::vector<std::future<result<void>>> ready;
        ready.reserve(count);
        threads.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            std::promise<result<void>> started;
            ready.push_back(started.get_future());
            try {
                threads.emplace_back([q = work, i, signal = std::move(started)](std::stop_token stop) mutable {
                    q->serve(i, stop, std::move(signal));
                });
            } catch (const std::system_error& e) {
                return failure(errc::worker_start, e.what());
            }
        }
        for (auto& future : ready) {
            auto status = future.get();
            if (!status)
                return status;
        }
        return {};
    }
};

template<class C, class F>
auto enqueue(const std::shared_ptr<workers<C>>& group, std::optional<std::size_t> affinity,
             F&& fn, submission_options options)
{
    auto item = std::make_shared<detail::work_item<C, F>>(std::forward<F>(fn));
    auto handle = item->output.consumer(item);
    if (!group) {
        item->output.set_value(detail::failure(errc::empty_pool, "moved-from async pool"));
        return handle;
    }
    auto work = group->work;
    item->owner = work;
    item->affinity = affinity;
    item->deadline = options.deadline;
    if (options.deadline)
        group->ensure_monitor();
    if (options.stop.stop_possible()) {
        item->external.emplace(options.stop, [weak = std::weak_ptr<detail::job<C>>(item)] {
            if (auto job = weak.lock())
                job->cancel();
        });
    }
    auto accepted = work->push(item, options);
    if (!accepted)
        item->output.set_value(unexpected(std::move(accepted.error())));
    return handle;
}

} // namespace detail

/// Fixed worker count, one private synchronous connection per worker.
template<class C>
class pool
{
    template<pool_factory F>
    friend auto make_pool(F, pool_options) -> result<pool<factory_connection_t<F>>>;

    friend struct detail::pool_access;
    std::shared_ptr<detail::workers<C>> workers_;

    template<class F>
    pool(pool_options options, F factory)
        : workers_(std::make_shared<detail::workers<C>>(options, std::move(factory))) {}

public:
    using connection_type = C;
    using source_type = C;
    REFQL_COPY_PROTECTOR(pool);
    REFQL_MOVE_DEFAULT(pool)

    [[nodiscard]] std::stop_token shutdown_token() const
    {
        return workers_ ? workers_->work->closing.get_token() : std::stop_token{};
    }

    /// Own the callback. A plain value or void is wrapped in result.
    template<class F> requires detail::callable<F, C>
    [[nodiscard]] auto schedule(F&& fn, submission_options options = {}) const
        -> operation<typename detail::checked<F, C>::value_type>
    {
        return detail::enqueue(workers_, std::nullopt, std::forward<F>(fn), options);
    }

    /// The original future-based interface for result-returning callbacks.
    template<class F> requires detail::callback<F, C>
    [[nodiscard]] auto submit(F&& fn, submission_options options = {}) const
        -> std::future<detail::outcome<F, C>>
    {
        return schedule(std::forward<F>(fn), options).future();
    }

    /// Close admission immediately. Destruction joins the worker threads.
    void shutdown(shutdown_policy policy = shutdown_policy::drain)
    {
        if (workers_) {
            auto work = workers_->work;
            work->shutdown(policy);
        }
    }
};

/// Wait for all worker-local opens. Startup either succeeds completely or
/// joins the started workers and propagates the failure to the caller.
template<pool_factory F>
[[nodiscard]] auto make_pool(F factory, pool_options options = {})
    -> result<pool<factory_connection_t<F>>>
{
    if (!options.workers || !options.capacity
        || options.workers > std::vector<std::jthread>{}.max_size()
        || options.capacity > std::deque<typename detail::queue<factory_connection_t<F>>::item>{}.max_size())
        return detail::failure(errc::invalid_options, "invalid async worker count or queue capacity");

    pool<factory_connection_t<F>> value(options, std::move(factory));
    if (auto started = value.workers_->start(options.workers); !started)
        return unexpected(std::move(started.error()));
    return value;
}

namespace detail {

struct pool_access
{
    template<class C> static const auto& group(const pool<C>& pool) { return pool.workers_; }
};

// Keep the transaction, callback and commit on a single worker. Cancellation
// before commit becomes a failed result so the existing guard rolls back.
template<class C, class F, class... Options>
auto transaction_job(const pool<C>& workers, F fn, submission_options submission, Options... options)
{
    return workers.schedule([fn = std::move(fn), deadline = submission.deadline,
                             ... options = std::move(options)](C& db, std::stop_token stop) mutable {
        auto body = [&](C& session, auto& tx) {
            auto call = [&] {
                if constexpr (std::invocable<F&, C&, decltype(tx), std::stop_token>)
                    return std::invoke(fn, session, tx, stop);
                else if constexpr (std::invocable<F&, C&, decltype(tx)>)
                    return std::invoke(fn, session, tx);
                else
                    return detail::invoke(fn, session, stop);
            };
            auto result = call();
            if (result && deadline && clock::now() >= *deadline)
                return decltype(result)(interrupted(errc::deadline_exceeded));
            if (result && stop.stop_requested())
                return decltype(result)(interrupted(errc::cancelled));
            return result;
        };
        return refql::detail::transact(db, body, options...);
    }, submission);
}

} // namespace detail

template<class C, class F>
[[nodiscard]] auto with_transaction(const pool<C>& workers, F fn, submission_options submission = {})
{
    return detail::transaction_job(workers, std::move(fn), submission);
}

template<class C, class Options, class F>
    requires requires(C& db, Options options) { db.begin_transaction(options); }
[[nodiscard]] auto with_transaction(const pool<C>& workers, Options options, F fn,
                                     submission_options submission = {})
{
    return detail::transaction_job(workers, std::move(fn), submission, std::move(options));
}

} // namespace refql::async

#include <refql/async/prepared.hpp>
#include <refql/async/stream.hpp>

#endif // REFQL_ASYNC_H
