#ifndef REFQL_POSTGRES_NOTIFICATIONS_H
#define REFQL_POSTGRES_NOTIFICATIONS_H

#include <refql/postgres/connection.hpp>

namespace refql::postgres {

struct notification
{
    std::string channel;
    std::string payload;
    int sender_pid;
};

/// One channel on an exclusively reserved session outside a transaction.
class listener
{
    struct state;
    std::unique_ptr<state> state_;
    explicit listener(std::unique_ptr<state>);
    friend result<listener> listen(connection&, std::string_view);

public:
    REFQL_COPY_PROTECTOR(listener);
    listener(listener&&) noexcept;
    listener& operator=(listener&&) noexcept;
    ~listener();

    [[nodiscard]] result<std::optional<notification>> wait(std::chrono::milliseconds timeout);
    [[nodiscard]] result<std::optional<notification>> poll() { return wait(std::chrono::milliseconds::zero()); }
    [[nodiscard]] result<void> close();
};

[[nodiscard]] result<listener> listen(connection&, std::string_view channel);
[[nodiscard]] result<void> notify(connection&, std::string_view channel, std::string_view payload = {});

} // namespace refql::postgres

#endif // REFQL_POSTGRES_NOTIFICATIONS_H
