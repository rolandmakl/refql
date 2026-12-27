#ifndef REFQL_POSTGRES_DIAGNOSTICS_H
#define REFQL_POSTGRES_DIAGNOSTICS_H

#include <functional>
#include <refql/postgres/connection.hpp>

namespace refql::postgres {

struct diagnostics
{
    std::string severity, sqlstate, message, detail, hint;
    std::string schema, table, column, constraint, datatype, context;
    std::optional<int> position;
};

/// The returned pointer borrows the error and is null for local failures.
[[nodiscard]] inline const diagnostics* diagnostics_of(const error& e) noexcept
{
    return std::any_cast<diagnostics>(&e.details);
}
const diagnostics* diagnostics_of(const error&&) = delete;

[[nodiscard]] inline bool is_unique_violation(const error& e) { return e.sqlstate == "23505"; }
[[nodiscard]] inline bool is_foreign_key_violation(const error& e) { return e.sqlstate == "23503"; }
[[nodiscard]] inline bool is_not_null_violation(const error& e) { return e.sqlstate == "23502"; }
[[nodiscard]] inline bool is_check_violation(const error& e) { return e.sqlstate == "23514"; }
[[nodiscard]] inline bool is_serialization_failure(const error& e) { return e.sqlstate == "40001"; }
[[nodiscard]] inline bool is_deadlock(const error& e) { return e.sqlstate == "40P01"; }
[[nodiscard]] inline bool is_query_canceled(const error& e) { return e.sqlstate == "57014"; }

using notice_callback = std::function<void(const diagnostics&)>;

class notice_subscription
{
    struct state;
    std::unique_ptr<state> state_;
    friend result<notice_subscription> notice_handler(connection&, notice_callback);
    explicit notice_subscription(std::unique_ptr<state>);

public:
    REFQL_COPY_PROTECTOR(notice_subscription);
    notice_subscription(notice_subscription&&) noexcept;
    notice_subscription& operator=(notice_subscription&&) noexcept;
    ~notice_subscription();
    [[nodiscard]] bool failed() const noexcept;
};

[[nodiscard]] result<notice_subscription> notice_handler(connection&, notice_callback);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_DIAGNOSTICS_H
