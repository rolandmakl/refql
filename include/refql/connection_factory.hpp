#ifndef REFQL_CONNECTION_FACTORY_H
#define REFQL_CONNECTION_FACTORY_H

#include <concepts>
#include <type_traits>
#include <refql/error.hpp>

namespace refql {

template<class F>
using factory_connection_t = typename std::invoke_result_t<const F&>::value_type;

/// A const callable that opens an owning session. Custom factories may be lambdas.
template<class F>
concept connection_factory = std::invocable<const F&>
    && std::same_as<std::invoke_result_t<const F&>, result<factory_connection_t<F>>>
    && std::move_constructible<factory_connection_t<F>>
    && requires(factory_connection_t<F>& db) {
        { db.close() } -> std::same_as<result<void>>;
    };

/// First local obstacle to reuse. An idle session may still have application settings.
enum class session_status {
    idle, closed, broken, busy, in_transaction, failed_transaction,
    pending_cleanup, callback_registered, outstanding_resource
};

/// Inspect under exclusive access. This never probes the server or resets the session.
template<class Connection>
    requires requires(const Connection& db) {
        { inspect_session(db) } noexcept -> std::same_as<session_status>;
    }
[[nodiscard]] bool pool_reusable(const Connection& db) noexcept
{
    return inspect_session(db) == session_status::idle;
}

} // namespace refql

#endif // REFQL_CONNECTION_FACTORY_H
