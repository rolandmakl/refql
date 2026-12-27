#include <refql/sqlite/configuration.hpp>
#include "session.hpp"

namespace refql::sqlite {

std::string_view version() noexcept { return sqlite3_libversion(); }
bool threadsafe() noexcept { return sqlite3_threadsafe() != 0; }

std::vector<std::string> compile_options()
{
    std::vector<std::string> options;
#ifdef REFQL_HAVE_COMPILEOPTION_GET
    for (int i = 0; ; ++i) {
        auto option = sqlite3_compileoption_get(i);
        if (!option)
            break;
        options.emplace_back(option);
    }
#endif
    return options;
}

result<bool> connection::read_only() const
{
    auto db = detail::session::get(*this, "read_only");
    if (!db)
        return refql::unexpected(db.error());
    return sqlite3_db_readonly(*db, "main") != 0;
}

result<std::string> connection::filename() const
{
    auto db = detail::session::get(*this, "filename");
    if (!db)
        return refql::unexpected(db.error());
    auto name = sqlite3_db_filename(*db, "main");
    return std::string(name ? name : "");
}

result<bool> connection::autocommit() const
{
    auto db = detail::session::get(*this, "autocommit");
    if (!db)
        return refql::unexpected(db.error());
    return sqlite3_get_autocommit(*db) != 0;
}

result<std::int64_t> connection::changes() const
{
    auto db = detail::session::get(*this, "changes");
    if (!db)
        return refql::unexpected(db.error());
    return sqlite3_changes64(*db);
}

result<std::int64_t> connection::total_changes() const
{
    auto db = detail::session::get(*this, "total_changes");
    if (!db)
        return refql::unexpected(db.error());
    return sqlite3_total_changes64(*db);
}

result<std::int64_t> connection::last_insert_rowid() const
{
    auto db = detail::session::get(*this, "last_insert_rowid");
    if (!db)
        return refql::unexpected(db.error());
    return sqlite3_last_insert_rowid(*db);
}

namespace {

constexpr std::array journals{"delete", "truncate", "persist", "memory", "wal", "off"};

result<journal_mode> journal(connection& db, std::string_view sql)
{
    auto stmt = db.prepare(sql);
    if (!stmt)
        return refql::unexpected(stmt.error());
    return detail::scalar<journal_mode>(*stmt, [](const row_view& row) -> result<journal_mode> {
        auto value = row.text(0);
        if (!value)
            return refql::unexpected(value.error());
        for (std::size_t i = 0; i < journals.size(); ++i)
            if (*value == journals[i])
                return static_cast<journal_mode>(i);
        return detail::failure(SQLITE_ERROR, "journal_mode", "unknown journal mode");
    });
}

result<int> setting(connection& db, const char* name)
{
    auto stmt = db.prepare(std::string("PRAGMA ") + name);
    if (!stmt)
        return refql::unexpected(stmt.error());
    return detail::scalar<int>(*stmt, [name](const row_view& row) -> result<int> {
        auto value = row.integer(0);
        if (!value)
            return refql::unexpected(value.error());
        if (!std::in_range<int>(*value))
            return detail::failure(SQLITE_RANGE, name, "setting out of range");
        return static_cast<int>(*value);
    });
}

result<void> change(connection& db, const char* name, int value, int low, int high)
{
    if (value < low || value > high)
        return detail::failure(SQLITE_RANGE, name, "setting out of range");
    // PRAGMA assignment accepts literals only. Names are private constants.
    auto status = db.execute(std::string("PRAGMA ") + name + "=" + std::to_string(value));
    if (!status)
        return status;
    auto actual = setting(db, name);
    if (!actual)
        return refql::unexpected(actual.error());
    if (*actual != value)
        return detail::failure(SQLITE_ERROR, name, "setting did not take effect");
    return {};
}

} // namespace

result<journal_mode> get_journal_mode(connection& db) { return journal(db, "PRAGMA main.journal_mode"); }

result<void> set_journal_mode(connection& db, journal_mode mode)
{
    auto i = static_cast<std::size_t>(mode);
    if (i >= journals.size())
        return detail::failure(SQLITE_RANGE, "journal_mode", "invalid mode");
    auto actual = journal(db, std::string("PRAGMA main.journal_mode=") + journals[i]);
    if (!actual)
        return refql::unexpected(actual.error());
    if (*actual != mode)
        return detail::failure(SQLITE_ERROR, "journal_mode", "journal mode did not take effect");
    return {};
}

result<synchronous> get_synchronous(connection& db)
{
    auto n = setting(db, "main.synchronous");
    if (!n)
        return refql::unexpected(n.error());
    return static_cast<synchronous>(*n);
}

result<void> set_synchronous(connection& db, synchronous mode)
{
    return change(db, "main.synchronous", static_cast<int>(mode), 0, 3);
}

result<temp_store> get_temp_store(connection& db)
{
    auto n = setting(db, "temp_store");
    if (!n)
        return refql::unexpected(n.error());
    return static_cast<temp_store>(*n);
}

result<void> set_temp_store(connection& db, temp_store mode)
{
    return change(db, "temp_store", static_cast<int>(mode), 0, 2);
}

result<int> get_cache_size(connection& db) { return setting(db, "main.cache_size"); }

result<void> set_cache_size(connection& db, int n)
{
    constexpr auto max = std::numeric_limits<int>::max();
    return change(db, "main.cache_size", n, -max, max);
}

result<std::chrono::milliseconds> get_busy_timeout(connection& db)
{
    auto n = setting(db, "busy_timeout");
    if (!n)
        return refql::unexpected(n.error());
    return std::chrono::milliseconds(*n);
}

result<void> set_busy_timeout(connection& db, std::chrono::milliseconds timeout)
{
    auto raw = detail::session::get(db, "busy_timeout");
    if (!raw)
        return refql::unexpected(raw.error());
    if (timeout.count() < 0 || !std::in_range<int>(timeout.count()))
        return detail::failure(SQLITE_RANGE, "busy_timeout", "invalid timeout");
    return detail::check(*raw, sqlite3_busy_timeout(*raw, static_cast<int>(timeout.count())), "busy_timeout");
}

result<int> get_wal_autocheckpoint(connection& db) { return setting(db, "wal_autocheckpoint"); }

result<void> set_wal_autocheckpoint(connection& db, int pages)
{
    auto raw = detail::session::get(db, "wal_autocheckpoint");
    if (!raw)
        return refql::unexpected(raw.error());
    if (pages < 0)
        return detail::failure(SQLITE_RANGE, "wal_autocheckpoint", "negative page count");
    return detail::check(*raw, sqlite3_wal_autocheckpoint(*raw, pages), "wal_autocheckpoint");
}

result<checkpoint_result> checkpoint(connection& db, checkpoint_mode mode)
{
    auto raw = detail::session::get(db, "checkpoint");
    if (!raw)
        return refql::unexpected(raw.error());
    constexpr std::array modes{SQLITE_CHECKPOINT_PASSIVE, SQLITE_CHECKPOINT_FULL,
                               SQLITE_CHECKPOINT_RESTART, SQLITE_CHECKPOINT_TRUNCATE};
    auto index = static_cast<std::size_t>(mode);
    if (index >= modes.size())
        return detail::failure(SQLITE_RANGE, "checkpoint", "invalid checkpoint mode");
    checkpoint_result result{};
    int rc = sqlite3_wal_checkpoint_v2(*raw, "main", modes[index], &result.log_frames, &result.checkpointed_frames);
    if (rc != SQLITE_OK)
        return detail::native_error(*raw, rc, "checkpoint");
    return result;
}

} // namespace refql::sqlite
