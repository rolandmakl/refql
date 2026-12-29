#ifndef REFQL_SQLITE_OPERATIONS_H
#define REFQL_SQLITE_OPERATIONS_H

#include <refql/operations.hpp>
#include <refql/sqlite/connection.hpp>
#include <refql/sqlite/policy.hpp>

namespace refql::sqlite {

[[nodiscard]] result<void> execute_create_view(connection&, std::string_view name,
    std::span<const std::string_view> columns, select_description);

struct rowid_result { std::int64_t value; };

template<std::same_as<std::int64_t> T>
[[nodiscard]] result<T> read_value(const rowid_result& key, int column)
{
    if (column != 0)
        return refql::unexpected(error{-1, -1, "expected key column zero", "insert_many"});
    return key.value;
}

class rowid_insert
{
    statement insert_;
    statement check_;
    std::string key_;

    rowid_insert(statement&& insert, statement&& check, std::string_view key)
        : insert_(std::move(insert)), check_(std::move(check)), key_(key) {}
    friend result<rowid_insert> prepare_ordered_insert(connection&, table_metadata, rowid_keys, ordered_use);
    friend result<void> execute_ordered_insert(rowid_insert&, ordered_insert_request<statement, rowid_result>);
    result<void> execute(ordered_insert_request<statement, rowid_result>);

public:
    REFQL_COPY_PROTECTOR(rowid_insert);
    rowid_insert(rowid_insert&&) noexcept = default;
    rowid_insert& operator=(rowid_insert&&) = delete;
};

[[nodiscard]] result<rowid_insert> prepare_ordered_insert(connection&, table_metadata, rowid_keys, ordered_use);
[[nodiscard]] result<void> execute_ordered_insert(rowid_insert&, ordered_insert_request<statement, rowid_result>);

[[nodiscard]] inline result<rowid_insert> prepare_ordered_insert(
    connection& db, table_metadata table, const policy_set<rowid_keys>& options, ordered_use use)
{
    return prepare_ordered_insert(db, table, options.get<rowid_keys>(), use);
}

[[nodiscard]] result<statement> prepare_insert_handle(connection&, insert_description);
[[nodiscard]] result<statement> prepare_mutation_handle(connection&, mutation_description);
[[nodiscard]] result<std::int64_t> execute_mutation(connection&, mutation_request<statement>);
[[nodiscard]] result<std::int64_t> execute_mutation(statement&, mutation_request<statement>);
[[nodiscard]] result<void> execute_bulk_find(statement&, bulk_find_request<statement, row_view>);
[[nodiscard]] change_limits bulk_change_limits(connection&, table_metadata, crud_operation);
[[nodiscard]] result<statement> prepare_bulk_change(connection&, table_metadata, crud_operation, std::size_t);
[[nodiscard]] std::size_t preferred_bulk_insert_size(connection&, table_metadata, bulk_output);
[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata);
[[nodiscard]] result<statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count);
[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata, bulk_output);
[[nodiscard]] result<statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count, bulk_output);
[[nodiscard]] result<std::int64_t> execute_bulk_insert_without_keys(statement&, bulk_count_request<statement>);
[[nodiscard]] result<std::int64_t> execute_bulk_insert_without_keys(connection&, bulk_count_request<statement>);
[[nodiscard]] result<void> execute_bulk_insert(statement&, bulk_insert_request<statement, row_view>);
[[nodiscard]] result<void> execute_bulk_insert(connection&, bulk_insert_request<statement, row_view>);

[[nodiscard]] result<statement> prepare_crud(connection&, table_metadata, crud_operation);
[[nodiscard]] result<void> execute_insert(statement&, insert_request<statement, row_view>);
[[nodiscard]] result<void> execute_find(statement&, find_request<statement, row_view>);
[[nodiscard]] result<void> execute_list(statement&, list_request<row_view>);
[[nodiscard]] result<std::int64_t> execute_update(statement&, update_request<statement>);
[[nodiscard]] result<std::int64_t> execute_erase(statement&, erase_request<statement>);

[[nodiscard]] result<void> execute_insert(connection&, insert_request<statement, row_view>);
[[nodiscard]] result<void> execute_find(connection&, find_request<statement, row_view>);
[[nodiscard]] result<void> execute_list(connection&, list_request<row_view>);
// A prepared stream shares the statement state until reset. Ordinary streams
// own their statement exclusively and finalize it on close.
class prepared_cursor
{
    std::optional<statement> stmt_;
    explicit prepared_cursor(statement& stmt) : stmt_(statement(stmt.state_)) {}
    static result<prepared_cursor> acquire(statement&, operation_callback<statement>);
    friend result<prepared_cursor> open_select(statement&, open_select_request<statement>);
    friend result<void> execute_select(statement&, select_request<statement, row_view>);
    friend result<std::optional<row_view>> next_row(prepared_cursor&);
    friend result<void> close_cursor(prepared_cursor&);

public:
    REFQL_COPY_PROTECTOR(prepared_cursor);
    prepared_cursor(prepared_cursor&&) noexcept = default;
    prepared_cursor& operator=(prepared_cursor&&) = delete;
    ~prepared_cursor() noexcept;
};

[[nodiscard]] std::size_t relationship_capacity(connection&);
[[nodiscard]] result<statement> prepare_relationship(connection&, table_metadata, relationship_request);
[[nodiscard]] result<statement> prepare_select_handle(connection&, select_description);
[[nodiscard]] result<void> execute_select(statement&, select_request<statement, row_view>);
[[nodiscard]] result<prepared_cursor> open_select(statement&, open_select_request<statement>);
[[nodiscard]] result<std::optional<row_view>> next_row(prepared_cursor&);
[[nodiscard]] result<void> close_cursor(prepared_cursor&);

[[nodiscard]] result<statement> open_select(connection&, open_select_request<statement>);
[[nodiscard]] result<std::optional<row_view>> next_row(statement&);
[[nodiscard]] result<void> close_cursor(statement&);
[[nodiscard]] result<void> execute_select(connection&, select_request<statement, row_view>);
[[nodiscard]] result<std::int64_t> execute_update(connection&, update_request<statement>);
[[nodiscard]] result<std::int64_t> execute_erase(connection&, erase_request<statement>);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_OPERATIONS_H
