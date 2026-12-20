#include <refql/postgres/operations.hpp>
#include "identifier.hpp"
#include "state.hpp"

#include <algorithm>
#include <limits>

namespace refql::postgres {
namespace {

using native_result = std::unique_ptr<PGresult, decltype(&PQclear)>;
constexpr auto operation = "insert_many";

// Keep the table definition stable until COPY completes. A binary field has
// no type tag on the wire, so even equally sized types must match by OID.
result<void> check_target(PGconn* db, const std::string& target, const auto& columns)
{
    const auto lock = "LOCK TABLE " + target + " IN ROW EXCLUSIVE MODE";
    native_result locked(PQexecParams(db, lock.c_str(), 0, nullptr, nullptr, nullptr, nullptr, 0), PQclear);
    if (!locked || PQresultStatus(locked.get()) != PGRES_COMMAND_OK)
        return detail::native_error(db, locked.get(), operation);

    const char* name = target.c_str();
    constexpr auto sql = R"(SELECT attname, atttypid FROM pg_catalog.pg_attribute
        WHERE attrelid = $1::pg_catalog.regclass AND attnum > 0 AND NOT attisdropped)";
    native_result fields(PQexecParams(db, sql, 1, nullptr, &name, nullptr, nullptr, 0), PQclear);
    if (!fields || PQresultStatus(fields.get()) != PGRES_TUPLES_OK)
        return detail::native_error(db, fields.get(), operation);
    for (const auto& [column, type] : columns) {
        bool found = false;
        for (int i = 0; i < PQntuples(fields.get()); ++i) {
            if (column == PQgetvalue(fields.get(), i, 0)) {
                found = std::to_string(type) == PQgetvalue(fields.get(), i, 1);
                break;
            }
        }
        if (!found)
            return detail::failure(operation, column + ": missing column or incompatible COPY type");
    }
    return {};
}

// The driver uses blocking libpq. Once COPY starts, all exits must send
// CopyDone or CopyFail and drain the final result before deferred cleanup.
class copy_session
{
    detail::connection_state& state_;
    bool sending_ = false;
    bool released_ = false;

    native_result end(const char* reason) noexcept
    {
        auto db = state_.db.get();
        sending_ = false;
        native_result result(nullptr, PQclear);
        if (PQputCopyEnd(db, reason) != 1) {
            state_.db.reset();
            return result;
        }
        while (auto* next = PQgetResult(db)) {
            if (!result || PQresultStatus(result.get()) == PGRES_COMMAND_OK)
                result.reset(next);
            else
                PQclear(next);
        }
        return result;
    }

    native_result release() noexcept
    {
        released_ = true;
        if (!state_.db || PQstatus(state_.db.get()) != CONNECTION_OK) {
            state_.db.reset();
            state_.busy = false;
            return {nullptr, PQclear};
        }
        return {state_.finish_busy(), PQclear};
    }

public:
    explicit copy_session(detail::connection_state& state) : state_(state) { state.busy = true; }
    REFQL_COPY_PROTECTOR(copy_session);
    REFQL_MOVE_PROTECTOR(copy_session);

    ~copy_session() noexcept
    {
        if (sending_)
            end("refql aborted COPY");
        if (!released_)
            release();
    }

    result<void> start(const std::string& sql, std::size_t count)
    {
        auto db = state_.db.get();
        native_result ready(PQexecParams(db, sql.c_str(), 0, nullptr, nullptr, nullptr, nullptr, 0), PQclear);
        if (!ready || PQresultStatus(ready.get()) != PGRES_COPY_IN)
            return detail::native_error(db, ready.get(), operation);
        sending_ = true;
        if (!PQbinaryTuples(ready.get()) || PQnfields(ready.get()) != static_cast<int>(count))
            return detail::failure(operation, "unexpected COPY format");
        return {};
    }

    result<std::int64_t> complete()
    {
        auto final = end(nullptr);
        auto cleanup = release();
        if (final && PQresultStatus(final.get()) != PGRES_COMMAND_OK)
            return detail::native_error(nullptr, final.get(), operation);
        if (!final || !state_.db)
            return detail::failure(operation, "failed to finish COPY");
        if (cleanup)
            return detail::native_error(nullptr, cleanup.get(), "COPY cleanup");
        return state_.receive(final.release(), operation).and_then(&result_buffer::affected_rows);
    }
};

// The 64 KiB transport block can split any field. Only a single encoded
// record and the block are retained regardless of the total input size.
class copy_buffer
{
    static constexpr std::size_t capacity = 64 * 1024;
    PGconn* db_;
    std::string bytes_;

public:
    explicit copy_buffer(PGconn* db) : db_(db)
    {
        bytes_.reserve(capacity);
        bytes_.append("PGCOPY\n\xff\r\n\0", 11);
        bytes_.append(8, '\0'); // no flags or extension data
    }

    bool flush()
    {
        if (!bytes_.empty() && PQputCopyData(db_, bytes_.data(), static_cast<int>(bytes_.size())) != 1)
            return false;
        bytes_.clear();
        return true;
    }

    bool append(std::string_view value)
    {
        while (!value.empty()) {
            const auto n = std::min(value.size(), capacity - bytes_.size());
            bytes_.append(value.data(), n);
            value.remove_prefix(n);
            if (bytes_.size() == capacity && !flush())
                return false;
        }
        return true;
    }

    template<std::integral T>
    bool number(T value)
    {
        if constexpr (std::endian::native == std::endian::little)
            value = std::byteswap(value);
        return append({reinterpret_cast<const char*>(&value), sizeof(value)});
    }
};

} // namespace

copy_insert::copy_insert(connection& db, table_definition table)
    : state_(db.state_), target_(detail::target(table)), sql_("COPY " + target_ + " (")
{
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        const auto& column = table.columns[i];
        if (column.generated)
            continue;
        if (!columns_.empty())
            sql_ += ", ";
        sql_ += detail::quote_identifier(column.name);
        columns_.emplace_back(column.name, std::to_underlying(table.types[i]));
    }
    sql_ += ") FROM STDIN (FORMAT binary)";
}

result<copy_insert> copy_insert::prepare(connection& db, table_definition table)
{
    if (!db.handle() || db.state_->busy || table.types.size() != table.columns.size())
        return detail::failure(operation, "unavailable connection or invalid COPY definition");
    copy_insert plan(db, table);
    if (plan.columns_.empty() || plan.columns_.size() > std::numeric_limits<std::int16_t>::max())
        return detail::failure(operation, "invalid COPY column count");
    return plan;
}

result<std::int64_t> copy_insert::run(streamed_insert_request<parameter_list> request)
{
    auto state = state_;
    if (!state || !state->db || state->busy)
        return detail::failure(operation, "connection unavailable");
    auto db = state->db.get();
    if (PQisnonblocking(db) || PQpipelineStatus(db) != PQ_PIPELINE_OFF
        || PQtransactionStatus(db) != PQTRANS_INTRANS)
        return detail::failure(operation, "binary COPY requires a blocking session in a healthy transaction");

    copy_session session(*state);
    if (auto status = check_target(db, target_, columns_); !status)
        return std::unexpected(std::move(status.error()));
    copy_buffer buffer(db);
    parameter_list params;
    params.reserve(columns_.size());
    if (auto status = session.start(sql_, columns_.size()); !status)
        return std::unexpected(std::move(status.error()));

    for (std::size_t i = 0; i < request.count; ++i) {
        params.clear();
        indexed_input<parameter_list> input{i, params};
        if (auto status = request.write(input); !status) {
            status.error().message = "input " + std::to_string(i) + ": " + status.error().message;
            return std::unexpected(std::move(status.error()));
        }
        if (state->pending_rollback)
            return detail::failure(operation, "transaction guard released during COPY");
        if (params.size() != columns_.size())
            return detail::failure(operation, "invalid COPY field count");
        if (!buffer.number(static_cast<std::int16_t>(params.size())))
            return detail::native_error(db, nullptr, operation);
        for (std::size_t j = 0; j < params.size(); ++j) {
            const auto& [type, bytes] = params.values_[j];
            if (type != columns_[j].second)
                return detail::failure(operation, "invalid COPY field type");
            const std::int32_t length = bytes ? static_cast<std::int32_t>(bytes->size()) : -1;
            if (!buffer.number(length) || (bytes && !buffer.append(*bytes)))
                return detail::native_error(db, nullptr, operation);
        }
    }
    if (!buffer.number(std::int16_t{-1}) || !buffer.flush())
        return detail::native_error(db, nullptr, operation);
    return session.complete();
}

} // namespace refql::postgres
