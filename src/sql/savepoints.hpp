#ifndef REFQL_SQL_SAVEPOINTS_H
#define REFQL_SQL_SAVEPOINTS_H

#include <algorithm>
#include <optional>
#include <vector>

#include <refql/savepoint.hpp>

namespace refql::sql {

// Prebuild the cleanup commands before creating the mark. Destruction must
// also work during exception unwinding and while a cursor reserves the session.
struct savepoints
{
    struct mark
    {
        std::uint64_t id;
        std::string rewind;
        std::string release;
    };

    std::uint64_t serial = 0;
    std::vector<mark> stack;
    std::optional<std::size_t> pending;

    void clear() noexcept
    {
        stack.clear();
        pending.reset();
    }

    result<std::uint64_t> open(auto& state)
    {
        const auto id = ++serial;
        auto name = "refql_sp_" + std::to_string(id);
        auto command = "SAVEPOINT " + name;
        stack.push_back({id, "ROLLBACK TO " + name, "RELEASE SAVEPOINT " + name});
        auto status = state.savepoint_command(command);
        if (!status) {
            stack.pop_back();
            return refql::unexpected(std::move(status.error()));
        }
        return id;
    }

    std::size_t position(std::uint64_t id) const noexcept
    {
        return std::ranges::find(stack, id, &mark::id) - stack.begin();
    }

    // A failed cleanup leaves an outstanding mark, blocking outer commit.
    void cleanup(auto& state) noexcept
    {
        if (!pending || state.savepoint_busy())
            return;
        const auto index = *pending;
        pending.reset();
        const auto& entry = stack[index];
        if (state.cleanup_command(entry.rewind) && state.cleanup_command(entry.release))
            stack.resize(index);
    }
};

} // namespace refql::sql

namespace refql {

template<class S, class T>
bool basic_savepoint<S, T>::active() const noexcept
{
    auto state = owner_.lock();
    if (!state || !state->transaction_active())
        return false;
    auto& marks = state->marks;
    return marks.position(id_) < marks.pending.value_or(marks.stack.size());
}

template<class S, class T>
basic_savepoint<S, T>::~basic_savepoint() noexcept
{
    if (!active())
        return;
    auto state = owner_.lock();
    auto& marks = state->marks;
    marks.pending = marks.position(id_);
    marks.cleanup(*state);
}

template<class S, class T>
result<void> basic_savepoint<S, T>::finish(bool accept)
{
    if (!active())
        return refql::unexpected(error{-1, -1, "inactive savepoint", "savepoint"});
    auto state = owner_.lock();
    if (state->savepoint_busy())
        return refql::unexpected(error{-1, -1, "connection busy", "savepoint"});
    auto& marks = state->marks;
    const auto index = marks.position(id_);
    if (accept && index + 1 != marks.stack.size())
        return refql::unexpected(error{-1, -1, "nested savepoint still active", "savepoint"});
    const auto& entry = marks.stack[index];
    auto status = state->savepoint_command(accept ? entry.release : entry.rewind);
    if (status)
        marks.stack.resize(accept ? index : index + 1);
    return status;
}

} // namespace refql

#endif // REFQL_SQL_SAVEPOINTS_H
