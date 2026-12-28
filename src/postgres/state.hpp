#ifndef REFQL_POSTGRES_STATE_H
#define REFQL_POSTGRES_STATE_H

#include <libpq-fe.h>
#include <refql/postgres/connection.hpp>

#include "../sql/savepoints.hpp"

namespace refql::postgres::detail {

refql::unexpected<error> failure(std::string operation, std::string message);
refql::unexpected<error> native_error(PGconn* db, PGresult* result, const char* operation);

// Construct pointers only after the owning parameter list has stopped growing.
struct arguments
{
    std::vector<Oid> types;
    std::vector<const char*> values;
    std::vector<int> lengths;
    std::vector<int> formats;

    arguments() = default;
    explicit arguments(const parameter_list& parameters) { assign(parameters); }

    void assign(const parameter_list& parameters)
    {
        types.clear();
        values.clear();
        lengths.clear();
        formats.clear();
        types.reserve(parameters.size());
        values.reserve(parameters.size());
        lengths.reserve(parameters.size());
        formats.reserve(parameters.size());
        for (const auto& [type, bytes] : parameters.values_) {
            types.push_back(type);
            values.push_back(bytes ? bytes->data() : nullptr);
            lengths.push_back(bytes ? static_cast<int>(bytes->size()) : 0);
            formats.push_back(1);
        }
    }

    int count() const { return static_cast<int>(types.size()); }
};

struct opening_config;

struct connection_state
{
    // Declared first so capacity is released after native teardown.
    std::shared_ptr<void> pool_slot;
    std::shared_ptr<const opening_config> config;
    sql::savepoints marks;
    bool transaction_active() const noexcept;
    bool savepoint_busy() const noexcept { return busy; }
    result<void> savepoint_command(const std::string& sql);
    bool cleanup_command(const std::string& sql) noexcept;

    std::unique_ptr<PGconn, decltype(&PQfinish)> db{nullptr, PQfinish};

    std::string schema = "public";
    std::string prefix = "public.";
    result<void> configure_schema(std::string_view name);

    bool notice_registered = false;
    bool busy = false;
    bool guard = false;
    bool pending_rollback = false;
    std::uint64_t serial = 0;
    std::size_t prepared = 0;
    std::vector<std::string> pending_close;

    PGresult* finish_busy(PGresult* error = nullptr) noexcept;
    result<result_buffer> receive(PGresult* raw, const char* operation);
};

struct session
{
    static const auto& state(const connection& db) { return db.state_; }
    static bool available(const connection& db) { return db.handle() && !db.state_->busy; }
};

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_STATE_H
