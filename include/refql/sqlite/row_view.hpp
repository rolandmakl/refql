#ifndef REFQL_SQLITE_ROW_VIEW_H
#define REFQL_SQLITE_ROW_VIEW_H

#include <refql/error.hpp>
#include <refql/detail/record_source.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

struct sqlite3_stmt;

namespace refql::sqlite {

enum class storage_class
{
    null,
    integer,
    real,
    text,
    blob,
};

namespace detail {

struct statement_state;
struct statement_reader;
template<class T, storage_class Storage> struct builtin_reader;

enum class extract_status : std::uint8_t
{
    ok,
    null,
    stale,
    range,
    mismatch,
    text_nomem,
    blob_nomem,
};

refql::unexpected<error> extraction_error(extract_status status);

} // namespace detail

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
    // Same storage checks and borrowing rules, with SQL NULL represented by nullopt.
    [[nodiscard]] result<std::optional<std::int64_t>> nullable_integer(int index) const;
    [[nodiscard]] result<std::optional<double>> nullable_real(int index) const;
    [[nodiscard]] result<std::optional<std::string_view>> nullable_text(int index) const;
    [[nodiscard]] result<std::optional<std::span<const std::byte>>> nullable_blob(int index) const;

private:
    std::weak_ptr<detail::statement_state> lifetime_;
    detail::statement_state* state_;
    int columns_;
    std::uint64_t generation_;

    friend class statement;
    friend struct detail::statement_reader;
    template<class T, storage_class Storage> friend struct detail::builtin_reader;
    friend bool change_record_source(const row_view&, refql::detail::record_source&);

    explicit row_view(const std::shared_ptr<detail::statement_state>&);

    bool current() const noexcept;
    detail::extract_status check_column(int index) const noexcept;

    // Only ok writes the output. Text and BLOB still borrow the current row.
    template<class Primitive>
    detail::extract_status read_primitive(int index, Primitive& value) const noexcept;
    template<class Value>
    result<Value> extract(int index) const;
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_ROW_VIEW_H
