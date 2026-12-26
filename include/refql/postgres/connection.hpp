#ifndef REFQL_POSTGRES_CONNECTION_H
#define REFQL_POSTGRES_CONNECTION_H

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

namespace detail { struct connection_state; struct arguments; class pipeline; }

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
    REFQL_MOVE_DEFAULT(result_buffer);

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
    REFQL_MOVE_DEFAULT(parameter_list);

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }
    void reserve(std::size_t count) { values_.reserve(count); }
    void clear() noexcept { values_.clear(); }
    // Append one network-order value or a typed NULL. Slots start at one.
    [[nodiscard]] result<void> bind(int slot, unsigned type, std::optional<std::string> bytes);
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

/// Move-only blocking PostgreSQL connection. A stream, pipeline or binary COPY reserves the session until it finishes.
class connection
{
    friend class cursor;
    friend class copy_insert;
    std::shared_ptr<detail::connection_state> state_;
    explicit connection(std::shared_ptr<detail::connection_state> state) : state_(std::move(state)) {}

public:
    REFQL_COPY_PROTECTOR(connection);
    REFQL_MOVE_DEFAULT(connection);

    /// Connect with libpq options and set UTF-8 client encoding.
    [[nodiscard]] static result<connection> open(std::string_view conninfo);
    [[nodiscard]] result<void> close();
    [[nodiscard]] pg_conn* handle() const noexcept;
    /// Execute one parameterized statement and buffer all results. COPY is unsupported.
    [[nodiscard]] result<result_buffer> execute(std::string_view sql, const parameter_list& parameters = {});
    [[nodiscard]] result<prepared_statement> prepare(std::string_view sql);
    [[nodiscard]] result<transaction> begin_transaction();
};

} // namespace refql::postgres

#endif // REFQL_POSTGRES_CONNECTION_H
