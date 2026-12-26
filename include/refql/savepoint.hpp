#ifndef REFQL_SAVEPOINT_H
#define REFQL_SAVEPOINT_H

#include <cstdint>
#include <memory>

#include <refql/error.hpp>
#include <refql/refql.hpp>

namespace refql {

/// Owns one mark in a transaction. The transaction may invalidate it at any time
/// by rolling back. Unaccepted changes are discarded on destruction.
template<class State, class Transaction>
class basic_savepoint
{
    friend Transaction;
    std::weak_ptr<State> owner_;
    std::uint64_t id_;

    basic_savepoint(const std::shared_ptr<State>& owner, std::uint64_t id) noexcept
        : owner_(owner), id_(id) {}

    result<void> finish(bool accept);

public:
    REFQL_COPY_PROTECTOR(basic_savepoint);
    basic_savepoint(basic_savepoint&&) noexcept = default;
    basic_savepoint& operator=(basic_savepoint&&) = delete;
    ~basic_savepoint() noexcept;

    [[nodiscard]] bool active() const noexcept;
    /// Rewind to this mark, invalidating newer marks. The mark remains reusable.
    [[nodiscard]] result<void> rollback() { return finish(false); }
    /// Close the innermost mark. The parent transaction still controls persistence.
    [[nodiscard]] result<void> commit() { return finish(true); }
};

} // namespace refql

#endif // REFQL_SAVEPOINT_H
