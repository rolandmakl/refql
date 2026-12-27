#include <refql/postgres/diagnostics.hpp>
#include "state.hpp"

#include <charconv>

namespace refql::postgres {
namespace {

diagnostics describe(const PGresult* result)
{
    auto field = [result](int id) {
        auto value = PQresultErrorField(result, id);
        return value ? value : "";
    };
    diagnostics info;
    info.severity = field(PG_DIAG_SEVERITY_NONLOCALIZED);
    if (info.severity.empty())
        info.severity = field(PG_DIAG_SEVERITY);
    info.sqlstate = field(PG_DIAG_SQLSTATE);
    info.message = field(PG_DIAG_MESSAGE_PRIMARY);
    info.detail = field(PG_DIAG_MESSAGE_DETAIL);
    info.hint = field(PG_DIAG_MESSAGE_HINT);
    info.schema = field(PG_DIAG_SCHEMA_NAME);
    info.table = field(PG_DIAG_TABLE_NAME);
    info.column = field(PG_DIAG_COLUMN_NAME);
    info.constraint = field(PG_DIAG_CONSTRAINT_NAME);
    info.datatype = field(PG_DIAG_DATATYPE_NAME);
    info.context = field(PG_DIAG_CONTEXT);
    std::string_view position = field(PG_DIAG_STATEMENT_POSITION);
    if (!position.empty()) {
        int value{};
        auto end = position.data() + position.size();
        auto [ptr, ec] = std::from_chars(position.data(), end, value);
        if (ec == std::errc{} && ptr == end && value > 0)
            info.position = value;
    }
    return info;
}

} // namespace

refql::unexpected<error> detail::native_error(PGconn* db, PGresult* result, const char* operation)
{
    if (!result)
        return failure(operation, db ? PQerrorMessage(db) : "connection unavailable");
    int status = PQresultStatus(result);
    auto info = describe(result);
    return refql::unexpected(error{status, status, PQresultErrorMessage(result), operation,
                                 info.sqlstate, std::move(info)});
}

struct notice_subscription::state
{
    std::shared_ptr<detail::connection_state> owner;
    notice_callback callback;
    PQnoticeReceiver previous = nullptr;
    bool failed = false;

    static void receive(void* p, const PGresult* notice) noexcept
    {
        auto& self = *static_cast<state*>(p);
        try {
            self.callback(describe(notice));
        } catch (...) {
            self.failed = true;
        }
    }

    ~state()
    {
        if (owner->db)
            PQsetNoticeReceiver(owner->db.get(), previous, nullptr);
        owner->notice_registered = false;
    }
};

notice_subscription::notice_subscription(std::unique_ptr<state> data) : state_(std::move(data)) {}
notice_subscription::notice_subscription(notice_subscription&&) noexcept = default;
notice_subscription& notice_subscription::operator=(notice_subscription&&) noexcept = default;
notice_subscription::~notice_subscription() = default;
bool notice_subscription::failed() const noexcept { return state_ && state_->failed; }

result<notice_subscription> notice_handler(connection& db, notice_callback callback)
{
    if (!detail::session::available(db) || !callback || detail::session::state(db)->notice_registered)
        return detail::failure("notice_handler", "unavailable connection, duplicate or empty handler");
    auto data = std::make_unique<notice_subscription::state>();
    data->owner = detail::session::state(db);
    data->callback = std::move(callback);
    data->previous = PQsetNoticeReceiver(db.handle(), notice_subscription::state::receive, data.get());
    data->owner->notice_registered = true;
    return notice_subscription(std::move(data));
}

} // namespace refql::postgres
