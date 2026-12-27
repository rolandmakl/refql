#include <refql/postgres/locks.hpp>
#include <refql/postgres/objects.hpp>
#include "state.hpp"

namespace refql::postgres {
namespace {

enum class action { acquire, attempt, release };

result<bool> lock_command(connection& db, advisory_key key, lock_scope scope, lock_mode mode, action operation)
{
    if ((mode != lock_mode::shared && mode != lock_mode::exclusive)
        || (scope != lock_scope::transaction && scope != lock_scope::session))
        return detail::failure("advisory_lock", "invalid mode or scope");
    if (scope == lock_scope::transaction && db.transaction_status() != transaction_state::in_transaction)
        return detail::failure("advisory_lock", "transaction lock requires a healthy transaction");
    std::string name = operation == action::attempt ? "pg_try_advisory_" : "pg_advisory_";
    if (scope == lock_scope::transaction)
        name += "xact_";
    name += operation == action::release ? "unlock" : "lock";
    if (mode == lock_mode::shared)
        name += "_shared";
    auto pair = std::get_if<lock_pair>(&key);
    auto params = pair ? parameters(pair->first, pair->second) : parameters(std::get<std::int64_t>(key));
    if (!params)
        return refql::unexpected(params.error());
    auto rows = db.execute("SELECT pg_catalog." + name + (pair ? "($1,$2)" : "($1)"), *params);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    if (rows->row_count() != 1)
        return detail::failure("advisory_lock", "missing lock result");
    if (operation == action::acquire)
        return true;
    return read_value<bool>(*rows->row(0), 0);
}

} // namespace

result<void> advisory_lock(connection& db, advisory_key key, lock_scope scope, lock_mode mode)
{
    auto locked = lock_command(db, key, scope, mode, action::acquire);
    if (!locked)
        return refql::unexpected(std::move(locked.error()));
    return {};
}

result<bool> try_advisory_lock(connection& db, advisory_key key, lock_scope scope, lock_mode mode)
{
    return lock_command(db, key, scope, mode, action::attempt);
}

result<bool> advisory_unlock(connection& db, advisory_key key, lock_mode mode)
{
    return lock_command(db, key, lock_scope::session, mode, action::release);
}

} // namespace refql::postgres
