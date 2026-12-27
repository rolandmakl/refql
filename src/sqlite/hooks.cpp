#include <refql/sqlite/hooks.hpp>
#include "session.hpp"

namespace refql::sqlite {

namespace detail {

struct hook_state
{
    std::shared_ptr<connection_state> owner;
    hook kind;
    bool failed = false;
    std::function<bool()> allow;
    std::function<void()> rollback;
    std::function<void(change_event)> update;
    std::function<void(std::string_view)> trace;

    static int check(void* p) noexcept
    {
        auto& self = *static_cast<hook_state*>(p);
        try {
            return !self.allow();
        } catch (...) {
            self.failed = true;
            return 1;
        }
    }

    static void rolled_back(void* p) noexcept
    {
        auto& self = *static_cast<hook_state*>(p);
        try {
            self.rollback();
        } catch (...) {
            self.failed = true;
        }
    }

    static void changed(void* p, int op, const char* schema, const char* table, sqlite3_int64 rowid) noexcept
    {
        auto& self = *static_cast<hook_state*>(p);
        auto action = op == SQLITE_INSERT ? change_kind::insert
                    : op == SQLITE_UPDATE ? change_kind::update : change_kind::erase;
        try {
            self.update({action, schema, table, rowid});
        } catch (...) {
            self.failed = true;
        }
    }

    static int traced(unsigned, void* p, void*, void* sql) noexcept
    {
        auto& self = *static_cast<hook_state*>(p);
        try {
            self.trace(static_cast<const char*>(sql));
        } catch (...) {
            self.failed = true;
        }
        return 0;
    }

    static result<subscription> install(connection& db, hook kind, auto member, auto callback, int interval = 1)
    {
        auto raw = session::get(db, "hook");
        if (!raw)
            return refql::unexpected(raw.error());
        if (!callback || interval <= 0)
            return failure(SQLITE_MISUSE, "hook", "invalid interval or empty callback");
        auto& slot = session::state(db)->hooks.at(static_cast<std::size_t>(kind));
        if (slot)
            return failure(SQLITE_BUSY, "hook", "already registered");
        auto state = std::make_unique<hook_state>();
        state->kind = kind;
        state.get()->*member = std::move(callback);
        switch (kind) {
        case hook::count: return failure(SQLITE_MISUSE, "hook", "invalid hook");
        case hook::progress: sqlite3_progress_handler(*raw, interval, check, state.get()); break;
        case hook::commit: sqlite3_commit_hook(*raw, check, state.get()); break;
        case hook::rollback: sqlite3_rollback_hook(*raw, rolled_back, state.get()); break;
        case hook::update: sqlite3_update_hook(*raw, changed, state.get()); break;
        case hook::trace:
            if (int rc = sqlite3_trace_v2(*raw, SQLITE_TRACE_STMT, traced, state.get()); rc != SQLITE_OK)
                return native_error(*raw, rc, "trace");
            break;
        }
        state->owner = session::state(db);
        slot = true;
        return subscription(std::move(state));
    }

    ~hook_state()
    {
        if (!owner)
            return;
        auto db = owner->db;
        switch (kind) {
        case hook::count: return;
        case hook::progress: sqlite3_progress_handler(db, 0, nullptr, nullptr); break;
        case hook::commit: sqlite3_commit_hook(db, nullptr, nullptr); break;
        case hook::rollback: sqlite3_rollback_hook(db, nullptr, nullptr); break;
        case hook::update: sqlite3_update_hook(db, nullptr, nullptr); break;
        case hook::trace: sqlite3_trace_v2(db, 0, nullptr, nullptr); break;
        }
        owner->hooks[static_cast<std::size_t>(kind)] = false;
    }
};

} // namespace detail

subscription::subscription(std::unique_ptr<detail::hook_state> state) : state_(std::move(state)) {}
subscription::subscription(subscription&&) noexcept = default;
subscription& subscription::operator=(subscription&&) noexcept = default;
subscription::~subscription() = default;
bool subscription::failed() const noexcept { return state_ && state_->failed; }

result<subscription> progress_handler(connection& db, int interval, std::function<bool()> callback)
{
    return detail::hook_state::install(db, detail::hook::progress, &detail::hook_state::allow,
                                       std::move(callback), interval);
}

result<subscription> progress_handler(connection& db, std::stop_token token, int interval)
{
    return progress_handler(db, interval, [token] { return !token.stop_requested(); });
}

result<subscription> commit_hook(connection& db, std::function<bool()> callback)
{
    return detail::hook_state::install(db, detail::hook::commit, &detail::hook_state::allow, std::move(callback));
}

result<subscription> rollback_hook(connection& db, std::function<void()> callback)
{
    return detail::hook_state::install(db, detail::hook::rollback, &detail::hook_state::rollback, std::move(callback));
}

result<subscription> update_hook(connection& db, std::function<void(change_event)> callback)
{
    return detail::hook_state::install(db, detail::hook::update, &detail::hook_state::update, std::move(callback));
}

result<subscription> trace(connection& db, std::function<void(std::string_view)> callback)
{
    return detail::hook_state::install(db, detail::hook::trace, &detail::hook_state::trace, std::move(callback));
}

} // namespace refql::sqlite
