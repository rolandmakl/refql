#ifndef REFQL_SQLITE_HOOKS_H
#define REFQL_SQLITE_HOOKS_H

#include <functional>
#include <stop_token>
#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

enum class change_kind { insert, update, erase };

struct change_event
{
    change_kind kind;
    std::string_view database, table;
    std::int64_t rowid;
};

namespace detail { struct hook_state; }

/// One registration per hook kind per connection. Never reenter the connection
/// or destroy the subscription from its callback. Views expire on return.
class subscription
{
public:
    REFQL_COPY_PROTECTOR(subscription);
    subscription(subscription&&) noexcept;
    subscription& operator=(subscription&&) noexcept;
    ~subscription();
    [[nodiscard]] bool failed() const noexcept;

private:
    friend struct detail::hook_state;
    explicit subscription(std::unique_ptr<detail::hook_state>);
    std::unique_ptr<detail::hook_state> state_;
};

/// Return true to continue. False requests cancellation or vetoes the commit.
[[nodiscard]] result<subscription> progress_handler(connection&, int interval, std::function<bool()>);
[[nodiscard]] result<subscription> progress_handler(connection&, std::stop_token, int interval = 1000);
[[nodiscard]] result<subscription> commit_hook(connection&, std::function<bool()>);
[[nodiscard]] result<subscription> rollback_hook(connection&, std::function<void()>);
[[nodiscard]] result<subscription> update_hook(connection&, std::function<void(change_event)>);
[[nodiscard]] result<subscription> trace(connection&, std::function<void(std::string_view)>);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_HOOKS_H
