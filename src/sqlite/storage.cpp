#include <refql/sqlite/storage.hpp>
#include "session.hpp"

#include <cstring>

namespace refql::sqlite {

struct backup::state
{
    std::shared_ptr<detail::connection_state> source, target;
    sqlite3_backup* handle = nullptr;
    bool complete = false;

    int release() noexcept
    {
        if (!handle)
            return SQLITE_OK;
        int rc = sqlite3_backup_finish(std::exchange(handle, nullptr));
        target->backup_target = false;
        return rc;
    }

    ~state() { release(); }
};

backup::backup() : state_(std::make_unique<state>()) {}
backup::backup(backup&&) noexcept = default;
backup& backup::operator=(backup&&) noexcept = default;
backup::~backup() = default;

result<backup> backup::start(connection& source, connection& destination)
{
    auto from = detail::session::get(source, "backup");
    auto to = detail::session::get(destination, "backup");
    if (!from || !to)
        return refql::unexpected(!from ? from.error() : to.error());
    if (*from == *to)
        return detail::failure(SQLITE_MISUSE, "backup", "identical source and destination");
    // No existing guard, cursor, callback or raw statement may use the target
    // between backup_init and backup_finish.
    if (detail::session::state(destination).use_count() != 1 || !sqlite3_get_autocommit(*to)
        || sqlite3_next_stmt(*to, nullptr))
        return detail::failure(SQLITE_BUSY, "backup", "destination is in use");

    backup copy;
    copy.state_->source = detail::session::state(source);
    copy.state_->target = detail::session::state(destination);
    copy.state_->handle = sqlite3_backup_init(*to, "main", *from, "main");
    if (!copy.state_->handle)
        return detail::native_error(*to, sqlite3_extended_errcode(*to), "backup_init");
    copy.state_->target->backup_target = true;
    return copy;
}

result<backup_progress> backup::step(int pages)
{
    if (!state_ || state_->complete || pages <= 0)
        return detail::failure(SQLITE_MISUSE, "backup_step", "inactive backup or nonpositive page count");
    auto handle = state_->handle;
    int rc = sqlite3_backup_step(handle, pages);
    if (rc != SQLITE_OK && rc != SQLITE_DONE)
        return detail::native_error(nullptr, rc, "backup_step");
    state_->complete = rc == SQLITE_DONE;
    return backup_progress{sqlite3_backup_remaining(handle), sqlite3_backup_pagecount(handle)};
}

bool backup::done() const noexcept { return state_ && state_->complete; }

result<void> backup::finish()
{
    auto owner = std::move(state_);
    if (!owner)
        return {};
    return detail::check(owner->target->db, owner->release(), "backup_finish");
}

struct blob::state
{
    std::shared_ptr<detail::connection_state> owner;
    sqlite3_blob* handle = nullptr;
    bool writable = false;

    ~state()
    {
        if (handle)
            sqlite3_blob_close(handle);
    }

    result<void> access(int offset, std::size_t count) const
    {
        if (owner->rowid_busy)
            return detail::failure(SQLITE_BUSY, "blob", "rowid insert in progress");
        int length = sqlite3_blob_bytes(handle);
        if (offset < 0 || offset > length || count > static_cast<std::size_t>(length - offset))
            return detail::failure(SQLITE_RANGE, "blob", "access beyond fixed BLOB size");
        return {};
    }
};

blob::blob() : state_(std::make_unique<state>()) {}
blob::blob(blob&&) noexcept = default;
blob& blob::operator=(blob&&) noexcept = default;
blob::~blob() = default;

result<blob> open_blob(connection& db, std::string_view table, std::string_view column,
                       std::int64_t rowid, blob_access access)
{
    auto raw = detail::session::get(db, "blob_open");
    if (!raw)
        return refql::unexpected(raw.error());
    if (!detail::valid_name(table) || !detail::valid_name(column)
        || (access != blob_access::read_only && access != blob_access::read_write))
        return detail::failure(SQLITE_MISUSE, "blob_open", "invalid name or access mode");
    blob stream;
    stream.state_->owner = detail::session::state(db);
    stream.state_->writable = access == blob_access::read_write;
    int rc = sqlite3_blob_open(*raw, "main", std::string(table).c_str(), std::string(column).c_str(),
                               rowid, stream.state_->writable, &stream.state_->handle);
    if (rc != SQLITE_OK)
        return detail::native_error(*raw, rc, "blob_open");
    return stream;
}

result<int> blob::size() const
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "blob_size", "closed BLOB");
    return sqlite3_blob_bytes(state_->handle);
}

result<void> blob::read(int offset, std::span<std::byte> bytes) const
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "blob_read", "closed BLOB");
    if (auto valid = state_->access(offset, bytes.size()); !valid || bytes.empty())
        return valid;
    return detail::check(state_->owner->db,
        sqlite3_blob_read(state_->handle, bytes.data(), static_cast<int>(bytes.size()), offset), "blob_read");
}

result<void> blob::write(int offset, std::span<const std::byte> bytes)
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "blob_write", "closed BLOB");
    if (!state_->writable)
        return detail::failure(SQLITE_READONLY, "blob_write", "read-only BLOB");
    if (auto valid = state_->access(offset, bytes.size()); !valid || bytes.empty())
        return valid;
    return detail::check(state_->owner->db,
        sqlite3_blob_write(state_->handle, bytes.data(), static_cast<int>(bytes.size()), offset), "blob_write");
}

result<void> blob::reopen(std::int64_t rowid)
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "blob_reopen", "closed BLOB");
    if (state_->owner->rowid_busy)
        return detail::failure(SQLITE_BUSY, "blob_reopen", "rowid insert in progress");
    auto status = detail::check(state_->owner->db, sqlite3_blob_reopen(state_->handle, rowid), "blob_reopen");
    if (!status)
        state_.reset(); // A failed reopen aborts the native handle.
    return status;
}

result<void> blob::close()
{
    auto owner = std::move(state_);
    if (!owner)
        return {};
    return detail::check(owner->owner->db, sqlite3_blob_close(std::exchange(owner->handle, nullptr)), "blob_close");
}

result<std::vector<std::byte>> serialize(connection& db)
{
    auto raw = detail::session::get(db, "serialize");
    if (!raw)
        return refql::unexpected(raw.error());
#ifdef REFQL_HAVE_SERIALIZE
    sqlite3_int64 length = 0;
    std::unique_ptr<unsigned char, decltype(&sqlite3_free)> data(
        sqlite3_serialize(*raw, "main", &length, 0), sqlite3_free);
    if (length == 0)
        return std::vector<std::byte>{};
    if (!data || !std::in_range<std::size_t>(length))
        return detail::failure(SQLITE_NOMEM, "serialize", "unable to copy database image");
    auto bytes = reinterpret_cast<const std::byte*>(data.get());
    return std::vector<std::byte>(bytes, bytes + length);
#else
    return detail::failure(SQLITE_ERROR, "serialize", "serialization unavailable");
#endif
}

result<connection> deserialize(std::span<const std::byte> image)
{
#ifdef REFQL_HAVE_DESERIALIZE
    auto db = connection::open(":memory:");
    if (!db || image.empty())
        return db;
    if (image.size() < 100 || !std::in_range<sqlite3_int64>(image.size())
        || std::memcmp(image.data(), "SQLite format 3", 16) != 0
        || image[18] != image[19] || (image[18] != std::byte{1} && image[18] != std::byte{2}))
        return detail::failure(SQLITE_NOTADB, "deserialize", "invalid SQLite image header");
    auto size = static_cast<sqlite3_int64>(image.size());
    auto data = static_cast<unsigned char*>(sqlite3_malloc64(size));
    if (!data)
        return detail::failure(SQLITE_NOMEM, "deserialize", "unable to allocate database image");
    std::memcpy(data, image.data(), image.size());
    // SQLite's in-memory VFS cannot open WAL images. Normalize the read
    // and write versions of our private snapshot as documented for deserialize.
    data[18] = data[19] = 1;
    // FREEONCLOSE transfers ownership even if sqlite3_deserialize fails.
    auto rc = sqlite3_deserialize(db->handle(), "main", data, size, size,
        SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE);
    if (rc != SQLITE_OK)
        return detail::native_error(db->handle(), rc, "deserialize");
    auto schema = db->prepare("SELECT 1 FROM main.sqlite_schema LIMIT 0");
    if (!schema)
        return refql::unexpected(schema.error());
    return db;
#else
    (void)image;
    return detail::failure(SQLITE_ERROR, "deserialize", "deserialization unavailable");
#endif
}

} // namespace refql::sqlite
