#ifndef REFQL_SQLITE_STATEMENT_H
#define REFQL_SQLITE_STATEMENT_H

#include <refql/refql.hpp>
#include <refql/sqlite/row_view.hpp>

#include <concepts>
#include <limits>
#include <optional>
#include <utility>

namespace refql::sqlite {

namespace detail { struct reset_guard; }

struct statement_statistics
{
    int full_scan_steps, sorts, autoindex_rows, vm_steps, reprepares, runs, memory_bytes;
};

/// Move-only prepared statement. Bind at one-based slots before stepping or after reset.
class statement
{
public:
    REFQL_COPY_PROTECTOR(statement);
    REFQL_MOVE_DEFAULT(statement);

    // One-based parameters. SQLite copies text and blob data before returning.
    [[nodiscard]] result<void> bind(int index, std::nullptr_t);
    [[nodiscard]] result<void> bind(int index, std::int64_t value);
    [[nodiscard]] result<void> bind(int index, double value);
    [[nodiscard]] result<void> bind(int index, const char* value);
    [[nodiscard]] result<void> bind(int index, std::string_view value);
    [[nodiscard]] result<void> bind(int index, std::span<const std::byte> value);

    template<std::integral T>
    [[nodiscard]] result<void> bind(int index, T value)
    {
        if constexpr (std::numeric_limits<T>::digits > std::numeric_limits<std::int64_t>::digits) {
            if (!std::in_range<std::int64_t>(value))
                return integer_overflow();
        }
        return bind(index, static_cast<std::int64_t>(value));
    }

    /// An empty optional means completion. Call reset() before another execution.
    [[nodiscard]] result<std::optional<row_view>> step();
    [[nodiscard]] result<void> execute(); // Only statements without result columns.
    [[nodiscard]] result<void> reset();   // Retains bound values.
    [[nodiscard]] result<void> clear_bindings();
    [[nodiscard]] result<void> finalize();
    [[nodiscard]] result<statement_statistics> statistics(bool reset = false) const;
    [[nodiscard]] sqlite3_stmt* handle() const noexcept;

private:
    std::shared_ptr<detail::statement_state> state_;

    static result<void> integer_overflow();

    friend class connection;
    friend class prepared_cursor;
    friend class rowid_insert;
    friend struct detail::reset_guard;
    friend struct detail::statement_reader;

    explicit statement(std::shared_ptr<detail::statement_state> state)
        : state_(std::move(state))
    { }

    result<void> check_binding(int index) const;
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_STATEMENT_H
