#include <refql/postgres/notifications.hpp>
#include "identifier.hpp"
#include "state.hpp"

#include <cerrno>
#include <limits>
#include <system_error>

namespace refql::postgres {
namespace {

bool valid_channel(std::string_view channel)
{
    return !channel.empty() && channel.size() <= 63 && channel.find('\0') == channel.npos;
}

using message_ptr = std::unique_ptr<PGnotify, decltype(&PQfreemem)>;

} // namespace

struct listener::state
{
    std::shared_ptr<detail::connection_state> owner;
    std::string channel;
    std::string unsubscribe;

    // UNLISTEN must run in autocommit. The reservation prevents BEGIN,
    // streams, pipelines and ordinary queries for the entire subscription.
    PGresult* release() noexcept
    {
        if (!owner)
            return nullptr;
        auto session = std::move(owner);
        auto db = session->db.get();
        auto response = PQexec(db, unsubscribe.c_str());
        if (!response || PQresultStatus(response) != PGRES_COMMAND_OK) {
            session->db.reset();
            session->busy = false;
            return response;
        }
        PQclear(response);
        // Discard notifications delivered before the UNLISTEN acknowledgement.
        while (auto message = PQnotifies(db))
            PQfreemem(message);
        return session->finish_busy();
    }

    ~state() { PQclear(release()); }
};

listener::listener(std::unique_ptr<state> data) : state_(std::move(data)) {}
listener::listener(listener&&) noexcept = default;
listener& listener::operator=(listener&&) noexcept = default;
listener::~listener() = default;

result<listener> listen(connection& db, std::string_view channel)
{
    if (!detail::session::available(db) || db.transaction_status() != transaction_state::idle
        || !valid_channel(channel))
        return detail::failure("listen", "expected an idle connection and a valid channel");

    // Taking ownership of an existing LISTEN would lose its notifications
    // and remove the caller's subscription when this guard closes.
    auto active = db.execute("SELECT 1 FROM pg_catalog.pg_listening_channels() LIMIT 1");
    if (!active)
        return refql::unexpected(active.error());
    if (active->row_count())
        return detail::failure("listen", "connection already has LISTEN subscriptions");
    auto data = std::make_unique<listener::state>();
    data->channel = channel;
    auto name = detail::quote_identifier(channel);
    data->unsubscribe = "UNLISTEN " + name;
    auto response = db.execute("LISTEN " + name);
    if (!response)
        return refql::unexpected(response.error());
    data->owner = detail::session::state(db);
    data->owner->busy = true;
    return listener(std::move(data));
}

result<void> listener::close()
{
    auto data = std::move(state_);
    if (!data)
        return {};
    auto session = data->owner;
    std::unique_ptr<PGresult, decltype(&PQclear)> error(data->release(), PQclear);
    if (error || !session->db)
        return detail::native_error(session->db.get(), error.get(), "unlisten");
    return {};
}

result<std::optional<notification>> listener::wait(std::chrono::milliseconds timeout)
{
    if (!state_ || timeout.count() < 0)
        return detail::failure("listen", "closed listener or negative timeout");
    auto db = state_->owner->db.get();
    auto socket = PQsocket(db);
    if (socket < 0)
        return detail::native_error(db, nullptr, "listen");
    auto now = PQgetCurrentTimeUSec();
    if (timeout.count() > (std::numeric_limits<decltype(now)>::max() - now) / 1000)
        return detail::failure("listen", "timeout outside libpq range");
    const auto deadline = now + timeout.count() * 1000;
    bool consumed = false;
    for (;;) {
        while (message_ptr message{PQnotifies(db), PQfreemem}) {
            if (state_->channel == message->relname)
                return notification{message->relname, message->extra, message->be_pid};
        }
        if (consumed && PQgetCurrentTimeUSec() >= deadline)
            return std::nullopt;
        int ready = PQsocketPoll(socket, 1, 0, deadline);
        if (!ready)
            return std::nullopt;
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            return detail::failure("listen", std::generic_category().message(errno));
        }
        if (!PQconsumeInput(db))
            return detail::native_error(db, nullptr, "listen");
        consumed = true;
    }
}

result<void> notify(connection& db, std::string_view channel, std::string_view payload)
{
    if (!valid_channel(channel))
        return detail::failure("notify", "invalid channel");
    parameter_list params;
    if (auto bound = bind_value(params, 1, std::string(channel)); !bound)
        return bound;
    if (auto bound = bind_value(params, 2, std::string(payload)); !bound)
        return bound;
    auto sent = db.execute("SELECT pg_catalog.pg_notify($1, $2)", params);
    if (!sent)
        return refql::unexpected(sent.error());
    return {};
}

} // namespace refql::postgres
