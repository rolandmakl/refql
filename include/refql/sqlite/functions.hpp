#ifndef REFQL_SQLITE_FUNCTIONS_H
#define REFQL_SQLITE_FUNCTIONS_H

#include <functional>
#include <variant>
#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

using sql_value = std::variant<std::monostate, std::int64_t, double, std::string, std::vector<std::byte>>;
using function_args = std::span<const sql_value>;
using scalar_function = std::function<result<sql_value>(function_args)>;

struct function_options
{
    int arity = -1; // variable
    bool deterministic = false;
    bool direct_only = true;
};

[[nodiscard]] result<void> create_function(connection&, std::string_view, scalar_function, function_options = {});

namespace detail {

struct aggregate_callbacks
{
    using step_type = std::function<result<void>(void*, function_args)>;
    std::function<std::shared_ptr<void>()> make;
    step_type step;
    step_type inverse;
    std::function<result<sql_value>(const void*)> value;
};

result<void> register_aggregate(connection&, std::string_view, aggregate_callbacks, function_options);
result<void> register_collation(connection&, std::string_view,
                                std::function<int(std::string_view, std::string_view)>);

template<class State>
auto state_step(auto callback)
{
    return [fn = std::move(callback)](void* state, function_args args) -> result<void> {
        return fn(*static_cast<State*>(state), args);
    };
}

template<class State>
aggregate_callbacks aggregate_for(auto step, auto value)
{
    return {[] { return std::make_shared<State>(); }, state_step<State>(std::move(step)), {},
        [fn = std::move(value)](const void* state) -> result<sql_value> {
            return fn(*static_cast<const State*>(state));
        }};
}

} // namespace detail

template<class State>
[[nodiscard]] result<void> create_aggregate(connection& db, std::string_view name, auto step, auto value,
                                           function_options options = {})
{
    return detail::register_aggregate(db, name,
        detail::aggregate_for<State>(std::move(step), std::move(value)), options);
}

template<class State>
[[nodiscard]] result<void> create_window_function(connection& db, std::string_view name, auto step,
                                                 auto inverse, auto value, function_options options = {})
{
    auto callbacks = detail::aggregate_for<State>(std::move(step), std::move(value));
    callbacks.inverse = detail::state_step<State>(std::move(inverse));
    return detail::register_aggregate(db, name, std::move(callbacks), options);
}

// SQLite has no error channel for a comparator. Require a nonthrowing total order.
template<class Compare>
    requires std::is_nothrow_invocable_r_v<int, const Compare&, std::string_view, std::string_view>
[[nodiscard]] result<void> create_collation(connection& db, std::string_view name, Compare compare)
{
    return detail::register_collation(db, name, std::move(compare));
}

} // namespace refql::sqlite

#endif // REFQL_SQLITE_FUNCTIONS_H
