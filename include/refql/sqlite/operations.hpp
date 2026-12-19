#pragma once

#include <refql/operations.hpp>
#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata);
[[nodiscard]] result<statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count);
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
[[nodiscard]] result<statement> open_select(connection&, open_select_request<statement>);
[[nodiscard]] result<std::optional<row_view>> next_row(statement&);
[[nodiscard]] result<void> close_cursor(statement&);
[[nodiscard]] result<void> execute_select(connection&, select_request<statement, row_view>);
[[nodiscard]] result<std::int64_t> execute_update(connection&, update_request<statement>);
[[nodiscard]] result<std::int64_t> execute_erase(connection&, erase_request<statement>);

} // namespace refql::sqlite
