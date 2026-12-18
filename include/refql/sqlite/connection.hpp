#pragma once

#include <refql/sqlite/statement.hpp>
#include <refql/sqlite/transaction.hpp>

struct sqlite3;

namespace refql::sqlite {

class connection
{
public:
    REFQL_COPY_PROTECTOR(connection);
    REFQL_MOVE_DEFAULT(connection);

    [[nodiscard]] static result<connection> open(std::string_view path);
    [[nodiscard]] result<void> close();
    [[nodiscard]] result<statement> prepare(std::string_view sql);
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
