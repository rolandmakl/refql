#pragma once

#include <refql/error.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

struct sqlite3_stmt;

namespace refql::sqlite {

namespace detail { struct statement_state; }

enum class storage_class
{
    null,
    integer,
    real,
    text,
    blob,
};

/// Borrows the current row until step, reset or finalization. Columns start at zero.
class row_view
{
public:
    [[nodiscard]] result<int> column_count() const;
    [[nodiscard]] result<std::string_view> column_name(int index) const;
    [[nodiscard]] result<storage_class> column_type(int index) const;
    [[nodiscard]] result<bool> is_null(int index) const;
    [[nodiscard]] result<std::int64_t> integer(int index) const;
    [[nodiscard]] result<double> real(int index) const;
    [[nodiscard]] result<std::string_view> text(int index) const;
    [[nodiscard]] result<std::span<const std::byte>> blob(int index) const;

private:
    std::weak_ptr<detail::statement_state> lifetime_;
    detail::statement_state* state_;
    int columns_;
    std::uint64_t generation_;

    friend class statement;

    explicit row_view(const std::shared_ptr<detail::statement_state>&);

    result<sqlite3_stmt*> current() const;
    result<sqlite3_stmt*> column(int index, int required_type = 0) const;
};

} // namespace refql::sqlite
