#ifndef REFQL_ERROR_H
#define REFQL_ERROR_H

#include <any>
#include <memory>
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

namespace expected_detail {

// Only non-void results use this specialization. Copies own independent
// diagnostics, while moving a failure transfers its allocation.
class boxed_diagnostic
{
    std::unique_ptr<error> diagnostic_;

public:
    template<class... Args> requires std::is_constructible_v<error, Args...>
    explicit boxed_diagnostic(Args&&... args)
        : diagnostic_(std::make_unique<error>(std::forward<Args>(args)...)) {}

    boxed_diagnostic(const boxed_diagnostic& other) : boxed_diagnostic(other.get()) {}
    boxed_diagnostic& operator=(const boxed_diagnostic& other)
    {
        if (this != &other)
            diagnostic_ = std::make_unique<error>(other.get());
        return *this;
    }
    boxed_diagnostic(boxed_diagnostic&&) noexcept = default;
    boxed_diagnostic& operator=(boxed_diagnostic&&) noexcept = default;

    // A moved-from failure remains a failure. Only a mutable access
    // to that source needs fresh storage for an empty diagnostic.
    const error& get() const noexcept
    {
        if (diagnostic_)
            return *diagnostic_;
        static const error empty{};
        return empty;
    }
    error& get()
    {
        if (!diagnostic_)
            diagnostic_ = std::make_unique<error>();
        return *diagnostic_;
    }
};

template<>
struct error_storage<error> { using type = boxed_diagnostic; };

} // namespace expected_detail

/// Checked success value or an owning error. Inspect the result before dereferencing.
template<class T>
using result = refql::expected<T, error>;

} // namespace refql

#endif // REFQL_ERROR_H
