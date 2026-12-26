#ifndef REFQL_RECORD_DECODER_H
#define REFQL_RECORD_DECODER_H

#include <refql/detail/mapping.hpp>
#include <refql/detail/record_source.hpp>

namespace refql {

/// Reuse a raw result's column positions. A new execution resolves names afresh.
/// The decoder does not extend the lifetime of a statement, result or row.
template<reflected_record T>
class record_decoder
{
    detail::column_layout<T> columns_;
    detail::record_source source_;

public:
    template<class Row>
        requires requires(const Row& row) { read_record<T>(row); }
    [[nodiscard]] result<T> decode(const Row& row)
    {
        if constexpr (requires { change_record_source(row, source_); read_mapped_record<T>(row, columns_); }) {
            if (change_record_source(row, source_))
                columns_.reset();
            return read_mapped_record<T>(row, columns_);
        } else {
            return read_record<T>(row);
        }
    }
};

} // namespace refql

#endif // REFQL_RECORD_DECODER_H
