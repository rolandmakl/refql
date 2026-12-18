#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
#include <utility>
#include <string_view>

#include <refql/error.hpp>
#include <refql/refql.hpp>

struct pg_conn;
struct pg_result;

namespace refql::postgres {

namespace detail { struct connection_state; struct arguments; }

[[nodiscard]] int client_version() noexcept;

class row_view
{
    std::weak_ptr<pg_result> owner_;
    int row_;
    friend class result_buffer;
    row_view(const std::shared_ptr<pg_result>& owner, int row) : owner_(owner), row_(row) {}
    result<pg_result*> checked(int index) const;

public:
    [[nodiscard]] result<int> column_count() const;
    [[nodiscard]] result<std::string_view> column_name(int index) const;
    [[nodiscard]] result<unsigned> column_type(int index) const;
    [[nodiscard]] result<bool> is_null(int index) const;
    // Borrowed binary bytes. Check the PostgreSQL type before decoding.
    [[nodiscard]] result<std::string_view> value(int index, unsigned type) const;
};

class result_buffer
{
    std::shared_ptr<pg_result> data_;
    friend struct detail::connection_state;
    friend class cursor;
    explicit result_buffer(pg_result* data);

public:
    REFQL_COPY_PROTECTOR(result_buffer);
    REFQL_MOVE_DEFAULT(result_buffer);

    [[nodiscard]] pg_result* handle() const noexcept { return data_.get(); }
    [[nodiscard]] int row_count() const noexcept;
    [[nodiscard]] int column_count() const noexcept;
    [[nodiscard]] result<row_view> row(int index) const;
    [[nodiscard]] result<std::int64_t> affected_rows() const;
};

class parameter_list
{
    friend struct detail::arguments;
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
    void clear() noexcept { values_.clear(); }
    // Append one network-order value or a typed NULL. Slots start at one.
    [[nodiscard]] result<void> bind(int slot, unsigned type, std::optional<std::string> bytes);
};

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

    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] result<void> commit() { return finish(true); }
    [[nodiscard]] result<void> rollback() { return finish(false); }
};

class prepared_statement
{
    std::shared_ptr<detail::connection_state> state_;
    std::string name_;
    std::vector<unsigned> types_;
    friend class connection;
    prepared_statement(std::shared_ptr<detail::connection_state> state, std::string name)
        : state_(std::move(state)), name_(std::move(name)) {}

public:
    REFQL_COPY_PROTECTOR(prepared_statement);
    prepared_statement(prepared_statement&&) noexcept = default;
    prepared_statement& operator=(prepared_statement&&) = delete;
    ~prepared_statement() noexcept;

    [[nodiscard]] result<result_buffer> execute(const parameter_list& parameters = {}) const;
    [[nodiscard]] result<void> close();
};

class connection
{
    friend class cursor;
    std::shared_ptr<detail::connection_state> state_;
    explicit connection(std::shared_ptr<detail::connection_state> state) : state_(std::move(state)) {}

public:
    REFQL_COPY_PROTECTOR(connection);
    REFQL_MOVE_DEFAULT(connection);

    [[nodiscard]] static result<connection> open(std::string_view conninfo);
    [[nodiscard]] result<void> close();
    [[nodiscard]] pg_conn* handle() const noexcept;
    [[nodiscard]] result<result_buffer> execute(std::string_view sql, const parameter_list& parameters = {});
    [[nodiscard]] result<prepared_statement> prepare(std::string_view sql);
    [[nodiscard]] result<transaction> begin_transaction();
};

} // namespace refql::postgres
