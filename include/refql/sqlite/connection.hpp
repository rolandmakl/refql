#ifndef REFQL_SQLITE_CONNECTION_H
#define REFQL_SQLITE_CONNECTION_H

#include <utility>
#include <chrono>
#include <refql/connection_factory.hpp>
#include <vector>
#include <refql/sqlite/statement.hpp>
#include <refql/sqlite/transaction.hpp>

struct sqlite3;

namespace refql::sqlite {

class connection_factory;

namespace detail { struct opening_config; struct session; }

enum class access_mode { read_only, read_write, read_write_create };

struct open_options
{
    access_mode access = access_mode::read_write_create;
    std::chrono::milliseconds busy_timeout{};
    bool uri = false;
};

[[nodiscard]] std::string_view version() noexcept;
[[nodiscard]] bool threadsafe() noexcept;
[[nodiscard]] std::vector<std::string> compile_options();

/// Move-only SQLite session. Serialize access to the connection and its dependents.
class connection
{
public:
    static constexpr bool pool_thread_affine = true;

    REFQL_COPY_PROTECTOR(connection);
    REFQL_MOVE_DEFAULT(connection)

    /// Open or create a database and enable foreign key enforcement. Use :memory: for private storage.
    [[nodiscard]] static result<connection> open(std::string_view path);
    [[nodiscard]] static result<connection> open(std::string_view path, open_options);
    [[nodiscard]] result<bool> read_only() const;
    [[nodiscard]] result<std::string> filename() const;
    [[nodiscard]] result<bool> autocommit() const;
    [[nodiscard]] result<std::int64_t> changes() const;
    [[nodiscard]] result<std::int64_t> total_changes() const;
    [[nodiscard]] result<std::int64_t> last_insert_rowid() const;
    /// Available only for a file-backed main database.
    [[nodiscard]] result<connection_factory> factory() const;
    [[nodiscard]] result<connection> reopen() const;
    [[nodiscard]] result<void> close();
    /// Prepare one statement. The returned statement keeps the session alive.
    [[nodiscard]] result<statement> prepare(std::string_view sql);
    /// Execute a statement without result columns. Use prepare and step for RETURNING.
    [[nodiscard]] result<void> execute(std::string_view sql);
    [[nodiscard]] result<transaction> begin_transaction();
    [[nodiscard]] result<transaction> begin_transaction(transaction_mode mode);
    [[nodiscard]] sqlite3* handle() const noexcept;

private:
    friend bool attach_pool_slot(connection&, const std::shared_ptr<void>&) noexcept;
    friend struct detail::session;
    friend class connection_factory;
    std::shared_ptr<detail::connection_state> state_;

    explicit connection(std::shared_ptr<detail::connection_state> state)
        : state_(std::move(state))
    { }
};

/// Copyable opening configuration. Each call creates an independent connection.
class connection_factory
{
    std::shared_ptr<const detail::opening_config> config_;
    friend class connection;
    explicit connection_factory(std::shared_ptr<const detail::opening_config> config)
        : config_(std::move(config)) {}

public:
    explicit connection_factory(std::string_view path);
    connection_factory(std::string_view path, open_options);
    [[nodiscard]] result<connection> open() const;
    [[nodiscard]] result<connection> operator()() const { return open(); }
};

[[nodiscard]] session_status inspect_session(const connection&) noexcept;
/// Local counts used to distinguish worker-owned prepared statements from leaked resources.
[[nodiscard]] std::pair<long, std::size_t> session_resources(const connection&) noexcept;
using refql::pool_reusable;
[[nodiscard]] result<void> pool_reset(connection&);
[[nodiscard]] result<void> pool_validate(connection&);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_CONNECTION_H
