#ifndef REFQL_ERROR_H
#define REFQL_ERROR_H

#include <any>
#include <string>

#include <refql/expected.hpp>

namespace refql {

/// An owning diagnostic. Native codes and SQLSTATE depend on the backend and failure site.
struct error
{
    int code;
    int extended_code;
    std::string message;
    std::string operation;
    std::string sqlstate{};
    std::any details{}; // Optional owning backend diagnostic, empty for local errors.
};

/// Checked success value or an owning error. Inspect the result before dereferencing.
template<class T>
using result = refql::expected<T, error>;

} // namespace refql

#endif // REFQL_ERROR_H
