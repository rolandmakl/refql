#pragma once

#include <refql/operations.hpp>
#include <refql/postgres/connection.hpp>

namespace refql::postgres {

[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata);
[[nodiscard]] result<prepared_statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count);
[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata, bulk_output);
[[nodiscard]] result<prepared_statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count, bulk_output);
[[nodiscard]] result<std::int64_t> execute_bulk_insert_without_keys(prepared_statement&, bulk_count_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_bulk_insert_without_keys(connection&, bulk_count_request<parameter_list>);
[[nodiscard]] result<void> execute_bulk_insert(prepared_statement&, bulk_insert_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_bulk_insert(connection&, bulk_insert_request<parameter_list, row_view>);

[[nodiscard]] result<prepared_statement> prepare_crud(connection&, table_metadata, crud_operation);
[[nodiscard]] result<void> execute_insert(prepared_statement&, insert_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_find(prepared_statement&, find_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_list(prepared_statement&, list_request<row_view>);
[[nodiscard]] result<std::int64_t> execute_update(prepared_statement&, update_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_erase(prepared_statement&, erase_request<parameter_list>);

[[nodiscard]] result<void> execute_insert(connection&, insert_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_find(connection&, find_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_list(connection&, list_request<row_view>);
[[nodiscard]] result<std::int64_t> execute_update(connection&, update_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_erase(connection&, erase_request<parameter_list>);

[[nodiscard]] result<prepared_statement> prepare_select_handle(connection&, select_description);
[[nodiscard]] result<void> execute_select(prepared_statement&, select_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_select(connection&, select_request<parameter_list, row_view>);

class cursor
{
    std::shared_ptr<detail::connection_state> state_;
    std::optional<result_buffer> current_;
    explicit cursor(const std::shared_ptr<detail::connection_state>& state) : state_(state) {}
    static result<cursor> start(auto& target, const parameter_list&, const char* sql = nullptr);
    pg_result* drain() noexcept;
    void accept(pg_result* data) { current_ = result_buffer(data); }

    friend result<cursor> open_select(prepared_statement&, open_select_request<parameter_list>);
    friend result<cursor> open_select(connection&, open_select_request<parameter_list>);
    friend result<std::optional<row_view>> next_row(cursor&);
    friend result<void> close_cursor(cursor&);

public:
    REFQL_COPY_PROTECTOR(cursor);
    cursor(cursor&&) noexcept = default;
    cursor& operator=(cursor&&) = delete;
    ~cursor() noexcept;
};

[[nodiscard]] result<cursor> open_select(prepared_statement&, open_select_request<parameter_list>);
[[nodiscard]] result<cursor> open_select(connection&, open_select_request<parameter_list>);
[[nodiscard]] result<std::optional<row_view>> next_row(cursor&);
[[nodiscard]] result<void> close_cursor(cursor&);

} // namespace refql::postgres
