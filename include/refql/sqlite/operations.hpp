#pragma once

#include <refql/operations.hpp>
#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

[[nodiscard]] result<void> execute_insert(connection&, insert_request<statement, row_view>);
[[nodiscard]] result<void> execute_find(connection&, find_request<statement, row_view>);
[[nodiscard]] result<void> execute_list(connection&, list_request<row_view>);
[[nodiscard]] result<void> execute_select(connection&, select_request<statement, row_view>);
[[nodiscard]] result<std::int64_t> execute_update(connection&, update_request<statement>);
[[nodiscard]] result<std::int64_t> execute_erase(connection&, erase_request<statement>);

} // namespace refql::sqlite
