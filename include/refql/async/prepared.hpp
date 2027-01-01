#ifndef REFQL_ASYNC_PREPARED_H
#define REFQL_ASYNC_PREPARED_H

#include <refql/async.hpp>

namespace refql::pmr { struct memory_resource; }

namespace refql::async {

namespace detail {

// A stop request racing a native failure must preserve the native diagnostic.
template<class Query, class T>
result<T> finish_stoppable(result<T> value, std::optional<clock::time_point> deadline)
{
    if (!value && std::any_cast<typename Query::interruption>(&value.error().details))
        return interrupted(deadline && clock::now() >= *deadline ? errc::deadline_exceeded : errc::cancelled);
    return value;
}

} // namespace detail

/// Move-only routing handle. The native object never leaves its worker.
template<class C, class Plan>
class prepared
{
    struct ticket
    {
        std::weak_ptr<detail::workers<C>> group;
        std::size_t index;
        std::weak_ptr<Plan> plan;

        ticket(std::weak_ptr<detail::workers<C>> g, std::size_t i, const std::shared_ptr<Plan>& p)
            : group(std::move(g)), index(i), plan(p) {}
        ~ticket()
        {
            if (auto owner = group.lock())
                owner->work->release(index);
        }
    };
    std::shared_ptr<ticket> route_;

    template<class DB, class F>
    friend auto prepare(const pool<DB>&, F, submission_options);

    prepared(std::weak_ptr<detail::workers<C>> group, detail::session<C>& worker, Plan&& plan)
    {
        auto local = std::make_shared<Plan>(std::move(plan));
        route_ = std::make_shared<ticket>(std::move(group), worker.index, local);
        worker.plans.push_back({route_, std::move(local)});
        worker.snapshot();
    }

    auto submit_input(auto&& input, submission_options options, auto... args) const
    {
        return schedule([input = std::move(input), deadline = options.deadline, args...]
            (Plan& plan, std::stop_token stop) mutable {
            if constexpr (requires { plan.execute_stoppable(stop, input, args...); }) {
                return detail::finish_stoppable<typename Plan::query_type>(
                    plan.execute_stoppable(stop, input, args...), deadline);
            } else {
                return plan.execute(input, args...);
            }
        }, options);
    }

public:
    using connection_type = C;
    using source_type = Plan;
    REFQL_COPY_PROTECTOR(prepared);
    REFQL_MOVE_DEFAULT(prepared)

    [[nodiscard]] std::stop_token shutdown_token() const
    {
        if (auto group = route_ ? route_->group.lock() : nullptr)
            return group->work->closing.get_token();
        return {};
    }

    template<class F>
        requires detail::callable<F, Plan> && detail::transferable<C, typename detail::checked<F, Plan>::value_type>
    [[nodiscard]] auto schedule(F fn, submission_options options = {}) const
    {
        using answer = detail::checked<F, Plan>;
        auto run = [route = route_, fn = std::move(fn)](C&, std::stop_token stop) mutable -> answer {
            auto plan = route->plan.lock();
            if (!plan)
                return detail::failure(errc::invalid_session, "prepared session was discarded");
            if constexpr (std::is_void_v<detail::outcome<F, Plan>>) {
                detail::invoke(std::move(fn), *plan, stop);
                return {};
            } else {
                return detail::invoke(std::move(fn), *plan, stop);
            }
        };
        return detail::enqueue<C>(route_ ? route_->group.lock() : nullptr,
                                  route_ ? route_->index : 0, std::move(run), options);
    }

    template<class Input> requires requires(Plan& plan, Input& input) { plan.execute(input); }
    [[nodiscard]] auto execute(Input input, submission_options options = {}) const
    {
        return submit_input(std::move(input), options);
    }

    [[nodiscard]] auto execute(submission_options options = {}) const
        requires requires(Plan& plan) { plan.execute(); }
    {
        return schedule([](Plan& plan) { return plan.execute(); }, options);
    }

    template<class Input, std::same_as<pmr::memory_resource> Memory>
        requires requires(Plan& plan, Input& input, Memory memory) { plan.execute(input, memory); }
    [[nodiscard]] auto execute(Input input, Memory memory, submission_options options = {}) const
    {
        return submit_input(std::move(input), options, memory);
    }

    template<class Input, std::same_as<pmr::memory_resource> Memory>
        requires requires(Plan& plan, Input& input, Memory memory) { plan.execute_batch(input, memory); }
    [[nodiscard]] auto execute_batch(Input input, Memory memory, submission_options options = {}) const
    {
        return schedule([input = std::move(input), memory](Plan& plan) {
            return plan.execute_batch(input, memory);
        }, options);
    }

    template<class Input> requires requires(Plan& plan, Input& input) { plan.execute_batch(input); }
    [[nodiscard]] auto execute_batch(Input input, submission_options options = {}) const
    {
        return schedule([input = std::move(input)](Plan& plan) { return plan.execute_batch(input); }, options);
    }
};

/// Prepare once on the selected session. The last ticket schedules local destruction.
template<class C, class F>
[[nodiscard]] auto prepare(const pool<C>& pool, F open, submission_options options = {})
{
    using plan_type = typename std::invoke_result_t<F, C&>::value_type;
    using handle = prepared<C, plan_type>;
    const auto& group = detail::pool_access::group(pool);
    auto run = [group = std::weak_ptr(group), open = std::move(open)]
        (detail::session<C>& worker, std::stop_token) mutable -> result<handle> {
        auto plan = std::invoke(std::move(open), *worker.db);
        if (!plan)
            return unexpected(std::move(plan.error()));
        return handle(group, worker, std::move(*plan));
    };
    return detail::enqueue(group, std::nullopt, detail::local_action{std::move(run)}, options);
}

} // namespace refql::async

#endif // REFQL_ASYNC_PREPARED_H
