#ifndef REFQL_SQLITE_TRANSACTION_H
#define REFQL_SQLITE_TRANSACTION_H

#include <refql/error.hpp>
#include <refql/savepoint.hpp>
#include <refql/refql.hpp>

#include <memory>

namespace refql::sqlite {

namespace detail { struct connection_state; }

enum class transaction_mode
{
    deferred,
    immediate,
    exclusive,
};

class transaction;
using savepoint = basic_savepoint<detail::connection_state, transaction>;

/// An unfinished transaction attempts rollback on destruction. Explicit rollback reports failures.
class transaction
{
public:
    REFQL_COPY_PROTECTOR(transaction);

    transaction(transaction&&) noexcept = default;
    transaction& operator=(transaction&&) = delete;
    ~transaction() noexcept;

    [[nodiscard]] result<savepoint> make_savepoint();
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] result<void> commit();
    [[nodiscard]] result<void> rollback();

private:
    std::shared_ptr<detail::connection_state> state_;

    friend class connection;

    explicit transaction(std::shared_ptr<detail::connection_state>) noexcept;

    result<void> finish(bool commit);
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_TRANSACTION_H
