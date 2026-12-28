#ifndef REFQL_POSTGRES_CONNECTION_H
#define REFQL_POSTGRES_CONNECTION_H

#include <chrono>
#include <refql/connection_factory.hpp>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
#include <utility>
#include <string_view>

#include <refql/error.hpp>
#include <refql/savepoint.hpp>
#include <refql/detail/record_source.hpp>
#include <refql/refql.hpp>

struct pg_conn;
struct pg_result;

namespace refql::postgres {

class copy_insert;

class connection_factory;

namespace detail { struct opening_config; struct connection_state; struct session; struct arguments; class pipeline; }

[[nodiscard]] int client_version() noexcept;

/// Borrows a row from its result buffer. Column numbers start at zero.
class row_view
{
    std::weak_ptr<pg_result> lifetime_;
    pg_result* data_;
    const unsigned* binary_types_;
    int columns_;
    int row_;
    // A chunk can outlive one step. Consult its position only while its
    // result owner is alive. Buffered and single-row reads omit this check.
    const int* position_ = nullptr;
    friend class cursor;
    friend class result_buffer;
    friend bool change_record_source(const row_view& row, refql::detail::record_source& source)
    {
        return source.changed(row.lifetime_);
    }
    row_view(const std::shared_ptr<pg_result>& owner, const unsigned* binary_types, int columns, int row)
        : lifetime_(owner), data_(owner.get()), binary_types_(binary_types), columns_(columns), row_(row) {}
    bool valid() const noexcept
    {
        return !lifetime_.expired() && (!position_ || *position_ == row_);
    }
    bool valid_column(int index) const noexcept;
    template<class Value>
    result<Value> read_binary(int index, unsigned type) const;

public:
    [[nodiscard]] result<int> column_count() const;
    [[nodiscard]] result<std::string_view> column_name(int index) const;
    [[nodiscard]] result<unsigned> column_type(int index) const;
    [[nodiscard]] result<bool> is_null(int index) const;
    // Borrowed binary bytes. Check the PostgreSQL type before decoding.
    [[nodiscard]] result<std::string_view> value(int index, unsigned type) const;
    [[nodiscard]] result<std::optional<std::string_view>> nullable_value(int index, unsigned type) const;
};

/// Owns a complete binary result independently of the connection. Moving transfers ownership.
class result_buffer
{
    std::shared_ptr<pg_result> data_;
    std::unique_ptr<unsigned[]> binary_types_;
    friend struct detail::connection_state;
    friend class cursor;
    explicit result_buffer(pg_result* data);
    void cache_binary_types();

public:
    REFQL_COPY_PROTECTOR(result_buffer);
    REFQL_MOVE_DEFAULT(result_buffer)

    [[nodiscard]] pg_result* handle() const noexcept { return data_.get(); }
    [[nodiscard]] int row_count() const noexcept;
    [[nodiscard]] int column_count() const noexcept;
    [[nodiscard]] result<row_view> row(int index) const;
    [[nodiscard]] result<std::int64_t> affected_rows() const;
};

/// An owning sequence of typed binary parameters. Bind consecutive slots starting at one.
class parameter_list
{
    friend struct detail::arguments;
    friend class copy_insert;
    struct parameter
    {
        unsigned type;
        std::optional<std::string> bytes;
    };
    std::vector<parameter> values_;

public:
    parameter_list() = default;
    REFQL_COPY_PROTECTOR(parameter_list);
    REFQL_MOVE_DEFAULT(parameter_list)

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }
    void reserve(std::size_t count) { values_.reserve(count); }
    void clear() noexcept { values_.clear(); }
    // Append one network-order value or a typed NULL. Slots start at one.
    [[nodiscard]] result<void> bind(int slot, unsigned type, std::optional<std::string> bytes);
};

struct open_options
{
    std::string host{};
    std::optional<int> port{};
    std::string database{};
    std::string user{};
    std::string application_name{};
    std::chrono::seconds connect_timeout{};
    std::string password{};
    std::string schema = "public";
};

enum class isolation_level { server_default, read_committed, repeatable_read, serializable };
enum class access_mode { server_default, read_only, read_write };
enum class transaction_state { idle, active, in_transaction, failed, unknown };

struct transaction_options
{
    isolation_level isolation{};
    access_mode access{};
    std::optional<bool> deferrable{};
};

class transaction;
using savepoint = basic_savepoint<detail::connection_state, transaction>;

/// Transaction guard. Roll back an aborted transaction before attempting further work.
class transaction
{
    std::shared_ptr<detail::connection_state> state_;
    friend class connection;
    explicit transaction(std::shared_ptr<detail::connection_state> state) : state_(std::move(state)) {}
    result<void> finish(bool commit);

public:
    REFQL_COPY_PROTECTOR(transaction);
    transaction(transaction&&) noexcept = default;
    transaction& operator=(transaction&&) = delete;
    ~transaction() noexcept;

    [[nodiscard]] result<savepoint> make_savepoint();
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] result<void> commit() { return finish(true); }
    [[nodiscard]] result<void> rollback() { return finish(false); }
};

/// A move-only named statement retaining its session. Parameter OIDs must match the prepared types.
class prepared_statement
{
    std::shared_ptr<detail::connection_state> state_;
    std::string name_;
    std::vector<unsigned> types_;
    friend class connection;
    friend class detail::pipeline;
    friend class cursor;
    prepared_statement(std::shared_ptr<detail::connection_state> state, std::string name)
        : state_(std::move(state)), name_(std::move(name)) {}

public:
    REFQL_COPY_PROTECTOR(prepared_statement);
    prepared_statement(prepared_statement&&) noexcept = default;
    prepared_statement& operator=(prepared_statement&&) = delete;
    ~prepared_statement() noexcept;

    [[nodiscard]] std::size_t parameter_count() const noexcept { return types_.size(); }
    [[nodiscard]] result<result_buffer> execute(const parameter_list& parameters = {}) const;
    [[nodiscard]] result<void> close();
};

/// Move-only blocking connection. Streams, pipelines, binary COPY and listeners reserve the session.
class connection
{
    friend bool attach_pool_slot(connection&, const std::shared_ptr<void>&) noexcept;
    friend struct detail::session;
    static result<connection> initialize(std::shared_ptr<detail::connection_state>);
    friend class cursor;
    friend class copy_insert;
    std::shared_ptr<detail::connection_state> state_;
    explicit connection(std::shared_ptr<detail::connection_state> state) : state_(std::move(state)) {}

public:
    static constexpr bool pool_thread_affine = false;

    REFQL_COPY_PROTECTOR(connection);
    REFQL_MOVE_DEFAULT(connection)

    /// Connect with libpq options and set UTF-8 client encoding.
    [[nodiscard]] static result<connection> open(std::string_view conninfo);
    [[nodiscard]] static result<connection> open(const open_options&);
    [[nodiscard]] static result<connection> open(std::string_view conninfo, std::string_view schema);
    /// Borrowed for the lifetime of the open session.
    [[nodiscard]] std::string_view schema() const noexcept;
    [[nodiscard]] std::string_view schema_prefix() const noexcept;
    [[nodiscard]] result<int> server_version() const;
    [[nodiscard]] result<std::string> database() const;
    [[nodiscard]] result<std::string> user() const;
    [[nodiscard]] result<std::string> host() const;
    [[nodiscard]] result<std::string> port() const;
    [[nodiscard]] result<int> backend_pid() const;
    [[nodiscard]] result<transaction_state> transaction_status() const;
    [[nodiscard]] result<bool> ssl_in_use() const;
    /// Available only when opened through an explicit factory, which retains credentials.
    [[nodiscard]] result<connection_factory> factory() const;
    [[nodiscard]] result<connection> reopen() const;
    [[nodiscard]] result<void> close();
    [[nodiscard]] pg_conn* handle() const noexcept;
    /// Execute one parameterized statement and buffer all results. COPY is unsupported.
    [[nodiscard]] result<result_buffer> execute(std::string_view sql, const parameter_list& parameters = {});
    [[nodiscard]] result<prepared_statement> prepare(std::string_view sql);
    [[nodiscard]] result<transaction> begin_transaction();
    [[nodiscard]] result<transaction> begin_transaction(transaction_options);
};

/// Copyable opening configuration. Each call creates an independent connection.
class connection_factory
{
    std::shared_ptr<const detail::opening_config> config_;
    friend class connection;
    explicit connection_factory(std::shared_ptr<const detail::opening_config> config)
        : config_(std::move(config)) {}

public:
    explicit connection_factory(std::string_view conninfo, std::string_view schema = "public");
    explicit connection_factory(open_options);
    [[nodiscard]] result<connection> open() const;
    [[nodiscard]] result<connection> operator()() const { return open(); }
};

[[nodiscard]] session_status inspect_session(const connection&) noexcept;
/// Local counts used to distinguish worker-owned prepared statements from leaked resources.
[[nodiscard]] std::pair<long, std::size_t> session_resources(const connection&) noexcept;
using refql::pool_reusable;
[[nodiscard]] result<void> pool_reset(connection&);
[[nodiscard]] result<void> pool_validate(connection&);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_CONNECTION_H
