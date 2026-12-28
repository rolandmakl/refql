#ifndef REFQL_CONNECTION_POOL_H
#define REFQL_CONNECTION_POOL_H

#include <algorithm>
#include <any>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include <refql/connection_factory.hpp>
#include <refql/refql.hpp>

namespace refql {

enum class pool_reset_policy { none, backend, discard };
enum class pool_validation_policy { local, probe };
enum class pool_replacement_policy { on_demand, replace_once };

struct pool_options
{
    std::size_t min_size = 0;
    std::size_t max_size = 1;
    pool_reset_policy reset = pool_reset_policy::none;
    pool_validation_policy validation = pool_validation_policy::local;
    pool_replacement_policy replacement = pool_replacement_policy::on_demand;
};

/// A consistent snapshot. The four session counts add up to total.
struct pool_stats
{
    std::size_t max_size = 0;
    std::size_t total = 0, idle = 0, leased = 0, pending = 0, retired = 0;
    std::size_t waiting = 0;
    std::uint64_t acquisitions = 0, reuses = 0, opens = 0, discards = 0;
    std::uint64_t waits = 0, timeouts = 0, cancellations = 0;
    bool closed = false;
};

enum class pool_errc { invalid_options, invalid_session, empty_pool, exhausted, timeout, cancelled, wrong_thread, closed };

[[nodiscard]] inline std::optional<pool_errc> pool_error_of(const error& e) noexcept
{
    if (auto* code = std::any_cast<pool_errc>(&e.details))
        return *code;
    return std::nullopt;
}

namespace detail {

inline unexpected<error> pool_failure(pool_errc code, const char* message)
{
    return unexpected(error{-1, -1, message, "connection_pool", {}, code});
}

template<class C>
concept resettable_session = requires(C& db) {
    { pool_reset(db) } -> std::same_as<result<void>>;
};

template<class C>
concept testable_session = requires(C& db) {
    { pool_validate(db) } -> std::same_as<result<void>>;
};

template<class C>
constexpr bool valid_policies(pool_options options)
{
    switch (options.reset) {
    case pool_reset_policy::none:
    case pool_reset_policy::discard: break;
    case pool_reset_policy::backend:
        if (!resettable_session<C>)
            return false;
        break;
    default: return false;
    }
    if (options.validation != pool_validation_policy::local
        && !(options.validation == pool_validation_policy::probe && testable_session<C>))
        return false;
    return options.replacement == pool_replacement_policy::on_demand
        || options.replacement == pool_replacement_policy::replace_once;
}

template<class C> struct pool_state;

template<class C>
constexpr bool thread_affine = [] {
    if constexpr (requires { C::pool_thread_affine; })
        return C::pool_thread_affine;
    return false;
}();

// A slot belongs to both the entry and the native session. Dropping an entry
// with live dependents retires it until the last native owner is destroyed.
template<class C>
struct pool_slot
{
    std::weak_ptr<pool_state<C>> owner;
    std::thread::id thread;
    bool pending = true;

    explicit pool_slot(const std::shared_ptr<pool_state<C>>& pool)
        : owner(pool), thread(pool->thread) {}

    ~pool_slot()
    {
        if (auto pool = owner.lock())
            pool->free_slot(pending);
    }

    bool accessible() const noexcept
    {
        if constexpr (thread_affine<C>)
            return std::this_thread::get_id() == thread;
        return true;
    }
};

template<class C>
struct pool_entry
{
    std::shared_ptr<pool_slot<C>> slot;
    C db;
    bool reused = false;
};

template<class C>
struct pool_state
{
    using entry = pool_entry<C>;
    std::mutex mutex;
    std::condition_variable_any available;
    std::vector<std::unique_ptr<entry>> idle;
    pool_stats counts;
    std::size_t deferred = 0; // Last N idle entries await disposal on the owner thread.
    const pool_options options;
    const std::thread::id thread = std::this_thread::get_id();

    explicit pool_state(pool_options opts) : options(opts) { counts.max_size = opts.max_size; }

    pool_stats snapshot()
    {
        std::lock_guard lock(mutex);
        auto copy = counts;
        copy.idle = idle.size() - deferred;
        copy.retired = copy.total - copy.pending - copy.leased - copy.idle;
        return copy;
    }

    // Drop idle sessions outside the lock. Slot destruction takes the same
    // mutex, and a connection destructor can itself perform blocking cleanup.
    void shutdown()
    {
        std::unique_lock lock(mutex);
        counts.closed = true;
        available.notify_all();
        while (!idle.empty()) {
            auto item = std::move(idle.back());
            idle.pop_back();
            if (deferred)
                --deferred;
            lock.unlock();
            item.reset();
            lock.lock();
        }
    }

    // Called with exclusive access. Leave space for every lease to return
    // without allocating in its destructor, even during stack unwinding.
    std::shared_ptr<pool_slot<C>> reserve_slot(const std::shared_ptr<pool_state>& owner)
    {
        const auto total = counts.total;
        if (total == idle.capacity())
            idle.reserve(total == 0 ? 1 : std::min(options.max_size, total * 2));
        auto slot = std::make_shared<pool_slot<C>>(owner);
        ++counts.total;
        ++counts.pending;
        return slot;
    }

    void free_slot(bool pending) noexcept
    {
        {
            std::lock_guard lock(mutex);
            --counts.total;
            if (pending)
                --counts.pending;
        }
        available.notify_one();
    }

    void put_back(std::unique_ptr<entry> item, bool discard) noexcept
    {
        // Never inspect or close a thread-confined session on a foreign return.
        const bool local = item->slot->accessible();
        const bool reusable = local && !discard && options.reset != pool_reset_policy::discard
                           && refql::pool_reusable(item->db);
        item->reused = true;
        {
            std::lock_guard lock(mutex);
            --counts.leased;
            if (!reusable || counts.closed) {
                ++counts.discards;
                if (local)
                    return;
            }
            idle.push_back(std::move(item));
            if constexpr (thread_affine<C>) {
                // Drain foreign returns first, even if a local lease came back
                // later. They may hold locks needed by the next borrower.
                if (!local)
                    ++deferred;
                else if (deferred)
                    std::swap(idle.back(), idle[idle.size() - 1 - deferred]);
            }
        }
        available.notify_one();
    }
};

} // namespace detail

template<class Connection> class connection_pool;

/// Exclusive access to a stable session until reset, destruction or transfer.
/// Finish all dependent operations before returning the lease.
template<class Connection>
class connection_lease
{
    friend class connection_pool<Connection>;
    using entry = detail::pool_entry<Connection>;
    std::unique_ptr<entry> item_;

    explicit connection_lease(std::unique_ptr<entry> item) noexcept : item_(std::move(item)) {}

    void finish(bool discard) noexcept
    {
        if (!item_)
            return;
        if (auto pool = item_->slot->owner.lock())
            pool->put_back(std::move(item_), discard);
        else
            item_.reset();
    }

public:
    REFQL_COPY_PROTECTOR(connection_lease);
    connection_lease(connection_lease&&) noexcept = default;
    connection_lease& operator=(connection_lease&& other) noexcept
    {
        if (this != &other) {
            reset();
            item_ = std::move(other.item_);
        }
        return *this;
    }
    ~connection_lease() noexcept { reset(); }

    [[nodiscard]] explicit operator bool() const noexcept { return item_ && item_->slot->accessible(); }
    [[nodiscard]] Connection* operator->() const noexcept { return *this ? std::addressof(item_->db) : nullptr; }
    [[nodiscard]] Connection& get() const noexcept { return *operator->(); }
    [[nodiscard]] Connection& operator*() const noexcept { return get(); }

    /// Return an idle session. Drop any session that fails local inspection.
    void reset() noexcept { finish(false); }

    /// Drop a session whose application-specific state must not be shared.
    void discard() noexcept { finish(true); }
};

template<class F>
concept pool_factory = connection_factory<F> && requires(const factory_connection_t<F>& db) {
    { refql::pool_reusable(db) } -> std::same_as<bool>;
};

/// Bounded, synchronous sessions. Only acquisition and return are synchronized.
/// Obey the thread restrictions of the factory and its connections.
template<class Connection>
class connection_pool
{
public:
    using connection_type = Connection;
    using lease_type = connection_lease<Connection>;
    using clock = std::chrono::steady_clock;

private:
    template<pool_factory F>
    friend auto make_pool(F, pool_options) -> result<connection_pool<factory_connection_t<F>>>;

    std::shared_ptr<detail::pool_state<Connection>> state_;
    std::function<result<Connection>()> open_;

    using entry = detail::pool_entry<Connection>;
    using slot_ptr = std::shared_ptr<detail::pool_slot<Connection>>;

    template<class F>
    connection_pool(F factory, pool_options options)
        : state_(std::make_shared<detail::pool_state<Connection>>(options)),
          open_([fn = std::make_shared<const F>(std::move(factory))] { return std::invoke(*fn); }) {}

    result<std::unique_ptr<entry>> open_session(slot_ptr slot) const
    {
        auto db = open_();
        if (!db)
            return unexpected(std::move(db.error()));
        if (!refql::pool_reusable(*db))
            return detail::pool_failure(pool_errc::invalid_session, "factory returned a non-idle session");
        if constexpr (requires { attach_pool_slot(*db, slot); }) {
            if (!attach_pool_slot(*db, slot))
                return detail::pool_failure(pool_errc::invalid_session, "session already belongs to a pool");
        }
        auto item = std::make_unique<entry>(std::move(slot), std::move(*db));
        std::lock_guard lock(state_->mutex);
        ++state_->counts.opens;
        return item;
    }

    result<void> prepare(entry& item) const
    {
        const auto& options = state_->options;
        if constexpr (detail::resettable_session<Connection>) {
            if (item.reused && options.reset == pool_reset_policy::backend) {
                if (auto reset = pool_reset(item.db); !reset)
                    return reset;
            }
        }
        if constexpr (detail::testable_session<Connection>) {
            if (options.validation == pool_validation_policy::probe) {
                if (auto validated = pool_validate(item.db); !validated)
                    return validated;
            }
        }
        if (!refql::pool_reusable(item.db))
            return detail::pool_failure(pool_errc::invalid_session, "session is not idle");
        return {};
    }

    // Linearize delivery with shutdown after any blocking open, reset or probe.
    result<lease_type> deliver(std::unique_ptr<entry> item) const
    {
        std::lock_guard lock(state_->mutex);
        auto& counts = state_->counts;
        if (counts.closed)
            return detail::pool_failure(pool_errc::closed, "pool is closed");
        item->slot->pending = false;
        --counts.pending;
        ++counts.leased;
        ++counts.acquisitions;
        counts.reuses += item->reused;
        return lease_type(std::move(item));
    }

    result<lease_type> open_lease(slot_ptr slot) const
    {
        auto item = open_session(std::move(slot));
        if (!item)
            return unexpected(std::move(item.error()));
        if (auto validated = prepare(**item); !validated)
            return unexpected(std::move(validated.error()));
        return deliver(std::move(*item));
    }

    result<lease_type> checkout(std::unique_ptr<entry> item) const
    {
        auto status = prepare(*item);
        if (status)
            return deliver(std::move(item));
        {
            std::lock_guard lock(state_->mutex);
            ++state_->counts.discards;
            if (state_->counts.closed)
                return detail::pool_failure(pool_errc::closed, "pool is closed");
        }
        if (state_->options.replacement != pool_replacement_policy::replace_once)
            return unexpected(std::move(status.error()));

        // Keep the reservation through one replacement. Never reuse it while
        // a native dependent still owns the failed session.
        auto slot = std::move(item->slot);
        item.reset();
        if (slot.use_count() != 1)
            return unexpected(std::move(status.error()));
        return open_lease(std::move(slot));
    }

    result<lease_type> take(bool immediate, std::optional<clock::time_point> deadline,
                            std::stop_token stop) const
    {
        if (!state_)
            return detail::pool_failure(pool_errc::empty_pool, "moved-from pool");
        auto& state = *state_;
        if constexpr (detail::thread_affine<Connection>) {
            if (state.thread != std::this_thread::get_id())
                return detail::pool_failure(pool_errc::wrong_thread, "pool belongs to another thread");
        }
        std::unique_lock lock(state.mutex);
        auto& counts = state.counts;
        auto ready = [&] { return counts.closed || !state.idle.empty() || counts.total < counts.max_size; };
        for (;;) {
            if (!ready() && !immediate && !stop.stop_requested()) {
                struct waiting_guard
                {
                    pool_stats& counts;
                    ~waiting_guard() { --counts.waiting; }
                } waiting{counts};
                ++counts.waits;
                ++counts.waiting;
                if (deadline)
                    state.available.wait_until(lock, stop, *deadline, ready);
                else
                    state.available.wait(lock, stop, ready);
            }
            if (counts.closed)
                return detail::pool_failure(pool_errc::closed, "pool is closed");
            if (stop.stop_requested()) {
                ++counts.cancellations;
                // Cancellation can race with the notification for a returned slot.
                if (ready())
                    state.available.notify_one();
                return detail::pool_failure(pool_errc::cancelled, "acquisition cancelled");
            }
            if (!ready()) {
                if (immediate)
                    return detail::pool_failure(pool_errc::exhausted, "all connections are in use");
                ++counts.timeouts;
                return detail::pool_failure(pool_errc::timeout, "acquisition timed out");
            }
            if (state.idle.empty()) {
                auto slot = state.reserve_slot(state_);
                lock.unlock();
                return open_lease(std::move(slot));
            }
            auto item = std::move(state.idle.back());
            state.idle.pop_back();
            if (state.deferred) {
                --state.deferred;
                lock.unlock();
                item.reset();
                lock.lock();
                continue;
            }
            item->slot->pending = true;
            ++counts.pending;
            lock.unlock();
            return checkout(std::move(item));
        }
    }

public:
    REFQL_COPY_PROTECTOR(connection_pool);
    REFQL_MOVE_DEFAULT(connection_pool)

    [[nodiscard]] pool_stats stats() const
    {
        return state_ ? state_->snapshot() : pool_stats{.closed = true};
    }

    /// Reject new acquisitions and wake waiters. Outstanding leases remain valid.
    [[nodiscard]] result<void> shutdown()
    {
        if (!state_)
            return detail::pool_failure(pool_errc::empty_pool, "moved-from pool");
        if constexpr (detail::thread_affine<Connection>) {
            if (state_->thread != std::this_thread::get_id())
                return detail::pool_failure(pool_errc::wrong_thread, "pool belongs to another thread");
        }
        state_->shutdown();
        return {};
    }

    /// Skip waiting for capacity. Creating a new connection can still block.
    [[nodiscard]] result<lease_type> try_acquire() const
    {
        return take(true, {}, {});
    }

    /// Cancellation and deadlines apply until a slot is claimed.
    [[nodiscard]] result<lease_type> acquire(std::stop_token stop = {}) const
    {
        return take(false, {}, stop);
    }

    [[nodiscard]] result<lease_type> acquire_until(clock::time_point deadline,
                                                   std::stop_token stop = {}) const
    {
        return take(false, deadline, stop);
    }

    template<class Rep, class Period>
    [[nodiscard]] result<lease_type> acquire_for(std::chrono::duration<Rep, Period> timeout,
                                                 std::stop_token stop = {}) const
    {
        auto now = clock::now();
        using ticks = std::chrono::duration<long double, clock::period>;
        if (!(timeout >= timeout.zero()))
            return detail::pool_failure(pool_errc::invalid_options, "invalid acquisition timeout");
        if (ticks(timeout) >= ticks(clock::time_point::max() - now))
            return acquire_until(clock::time_point::max(), stop);
        return acquire_until(now + std::chrono::ceil<clock::duration>(ticks(timeout)), stop);
    }
};

/// Open min_size sessions now. Subsequent acquisitions may grow up to max_size.
template<pool_factory F>
[[nodiscard]] auto make_pool(F factory, pool_options options = {})
    -> result<connection_pool<factory_connection_t<F>>>
{
    using pool_type = connection_pool<factory_connection_t<F>>;
    using connection = factory_connection_t<F>;
    if (!options.max_size || options.min_size > options.max_size
        || options.max_size > std::vector<std::unique_ptr<connection>>{}.max_size())
        return detail::pool_failure(pool_errc::invalid_options, "invalid connection pool size limits");

    if (!detail::valid_policies<connection>(options))
        return detail::pool_failure(pool_errc::invalid_options, "unsupported connection pool policy");
    pool_type pool(std::move(factory), options);
    for (std::size_t i = 0; i < options.min_size; ++i) {
        auto db = pool.open_session(pool.state_->reserve_slot(pool.state_));
        if (!db)
            return unexpected(std::move(db.error()));
        (*db)->slot->pending = false;
        --pool.state_->counts.pending;
        pool.state_->idle.push_back(std::move(*db));
    }
    return pool;
}

namespace detail {

template<class R, class C>
concept scoped_result = requires { typename R::value_type; }
    && std::same_as<R, result<typename R::value_type>>
    && !std::same_as<typename R::value_type, C>
    && !std::same_as<typename R::value_type, connection_lease<C>>
    && !std::is_pointer_v<typename R::value_type>
    && !std::ranges::view<typename R::value_type>;

template<class C, class F>
concept connection_callback = scoped_result<std::invoke_result_t<F, C&>, C>;

template<class C>
using transaction_for = typename decltype(std::declval<C&>().begin_transaction())::value_type;

template<class C, class F>
concept transaction_callback = requires { typename transaction_for<C>; }
    && (connection_callback<C, F> || scoped_result<std::invoke_result_t<F, C&, transaction_for<C>&>, C>);

template<class C, class F, class... Options>
auto transact(C& db, F&& fn, Options&&... options)
{
    auto tx = db.begin_transaction(std::forward<Options>(options)...);
    auto invoke = [&] {
        if constexpr (connection_callback<C, F>)
            return std::invoke(std::forward<F>(fn), db);
        else
            return std::invoke(std::forward<F>(fn), db, *tx);
    };
    using outcome = decltype(invoke());
    if (!tx)
        return outcome(unexpected(std::move(tx.error())));
    auto value = invoke();
    // The existing guard handles rollback on errors and stack unwinding.
    if (value) {
        if (auto committed = tx->commit(); !committed)
            return outcome(unexpected(std::move(committed.error())));
    }
    return value;
}

} // namespace detail

/// Borrow the concrete session for one synchronous callback returning result<T>.
template<class C, class F> requires detail::connection_callback<C, F>
[[nodiscard]] auto with_connection(const connection_pool<C>& pool, F&& fn, std::stop_token stop = {})
    -> std::invoke_result_t<F, C&>
{
    auto lease = pool.acquire(stop);
    if (!lease)
        return unexpected(std::move(lease.error()));
    return std::invoke(std::forward<F>(fn), lease->get());
}

/// Commit on success. A two-argument callback may use the guard for savepoints.
template<class C, class F> requires detail::transaction_callback<C, F>
[[nodiscard]] auto with_transaction(const connection_pool<C>& pool, F&& fn, std::stop_token stop = {})
{
    return with_connection(pool, [&](C& db) {
        return detail::transact(db, std::forward<F>(fn));
    }, stop);
}

template<class C, class Options, class F>
    requires detail::transaction_callback<C, F> && requires(C& db, Options&& options) {
        db.begin_transaction(std::forward<Options>(options));
    }
[[nodiscard]] auto with_transaction(const connection_pool<C>& pool, Options&& options, F&& fn,
                                     std::stop_token stop = {})
{
    return with_connection(pool, [&](C& db) {
        return detail::transact(db, std::forward<F>(fn), std::forward<Options>(options));
    }, stop);
}

} // namespace refql

#endif // REFQL_CONNECTION_POOL_H
