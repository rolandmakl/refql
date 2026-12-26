#ifndef REFQL_SQLITE_CONNECTION_H
#define REFQL_SQLITE_CONNECTION_H

#include <refql/sqlite/statement.hpp>
#include <refql/sqlite/transaction.hpp>

struct sqlite3;

namespace refql::sqlite {

/// Move-only SQLite session. Serialize access to the connection and its dependents.
class connection
{
public:
    REFQL_COPY_PROTECTOR(connection);
    REFQL_MOVE_DEFAULT(connection);

    /// Open or create a database and enable foreign key enforcement. Use :memory: for private storage.
    [[nodiscard]] static result<connection> open(std::string_view path);
    [[nodiscard]] result<void> close();
    /// Prepare one statement. The returned statement keeps the session alive.
    [[nodiscard]] result<statement> prepare(std::string_view sql);
    /// Execute a statement without result columns. Use prepare and step for RETURNING.
    [[nodiscard]] result<void> execute(std::string_view sql);
    [[nodiscard]] result<transaction> begin_transaction();
    [[nodiscard]] result<transaction> begin_transaction(transaction_mode mode);
    [[nodiscard]] sqlite3* handle() const noexcept;

private:
    std::shared_ptr<detail::connection_state> state_;

    explicit connection(std::shared_ptr<detail::connection_state> state)
        : state_(std::move(state))
    { }
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_CONNECTION_H
