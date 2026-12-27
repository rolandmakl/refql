#include <refql/postgres/large_object.hpp>
#include "state.hpp"

#include <cstdio>
#include <libpq/libpq-fs.h>

namespace refql::postgres {
namespace {

bool usable(connection& db)
{
    return detail::session::available(db) && db.transaction_status() == transaction_state::in_transaction;
}

} // namespace

result<object_id> create_large_object(connection& db)
{
    if (!usable(db))
        return detail::failure("lo_create", "expected an available transaction");
    auto id = lo_create(db.handle(), InvalidOid);
    if (!id)
        return detail::native_error(db.handle(), nullptr, "lo_create");
    return id;
}

result<void> unlink_large_object(connection& db, object_id id)
{
    if (!usable(db) || !id)
        return detail::failure("lo_unlink", "expected an available transaction and object id");
    if (lo_unlink(db.handle(), id) < 0)
        return detail::native_error(db.handle(), nullptr, "lo_unlink");
    return {};
}

result<large_object> open_large_object(connection& db, object_id id, object_access access)
{
    if (!usable(db) || !id)
        return detail::failure("lo_open", "expected an available transaction and object id");
    int flags;
    switch (access) {
    case object_access::read: flags = INV_READ; break;
    case object_access::write: flags = INV_WRITE; break;
    case object_access::read_write: flags = INV_READ | INV_WRITE; break;
    default: return detail::failure("lo_open", "invalid access mode");
    }
    int fd = lo_open(db.handle(), id, flags);
    if (fd < 0)
        return detail::native_error(db.handle(), nullptr, "lo_open");
    return large_object(detail::session::state(db), fd, access);
}

large_object::large_object(std::shared_ptr<detail::connection_state> state, int fd, object_access access)
    : state_(std::move(state)), descriptor_(fd), access_(access)
{
    state_->busy = true;
}

bool large_object::available() const noexcept
{
    return state_ && !state_->pending_rollback && state_->db && PQtransactionStatus(state_->db.get()) == PQTRANS_INTRANS;
}

int large_object::release() noexcept
{
    if (!state_)
        return 0;
    auto session = std::move(state_);
    auto db = session->db.get();
    // In a failed transaction PostgreSQL discards descriptors on rollback.
    int status = PQtransactionStatus(db) == PQTRANS_INTRANS ? lo_close(db, descriptor_) : -1;
    auto cleanup = session->finish_busy();
    if (cleanup) {
        PQclear(cleanup);
        return -1;
    }
    return status;
}

large_object::~large_object() { release(); }

result<void> large_object::close()
{
    auto owner = state_;
    if (release() < 0)
        return detail::native_error(owner->db.get(), nullptr, "lo_close");
    return {};
}

result<std::size_t> large_object::read(std::span<std::byte> bytes)
{
    if (!available() || access_ == object_access::write || !std::in_range<int>(bytes.size()))
        return detail::failure("lo_read", "unavailable read or excessive length");
    if (bytes.empty())
        return 0;
    int count = lo_read(state_->db.get(), descriptor_, reinterpret_cast<char*>(bytes.data()), bytes.size());
    if (count < 0)
        return detail::native_error(state_->db.get(), nullptr, "lo_read");
    return count;
}

result<std::size_t> large_object::write(std::span<const std::byte> bytes)
{
    if (!available() || access_ == object_access::read || !std::in_range<int>(bytes.size()))
        return detail::failure("lo_write", "unavailable write or excessive length");
    if (bytes.empty())
        return 0;
    int count = lo_write(state_->db.get(), descriptor_, reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (count < 0)
        return detail::native_error(state_->db.get(), nullptr, "lo_write");
    return count;
}

result<std::int64_t> large_object::seek(std::int64_t offset, seek_origin origin)
{
    if (!available())
        return detail::failure("lo_seek", "object unavailable");
    int start;
    switch (origin) {
    case seek_origin::begin: start = SEEK_SET; break;
    case seek_origin::current: start = SEEK_CUR; break;
    case seek_origin::end: start = SEEK_END; break;
    default: return detail::failure("lo_seek", "invalid origin");
    }
    auto pos = lo_lseek64(state_->db.get(), descriptor_, offset, start);
    if (pos < 0)
        return detail::native_error(state_->db.get(), nullptr, "lo_seek");
    return pos;
}

result<std::int64_t> large_object::tell() const
{
    if (!available())
        return detail::failure("lo_tell", "object unavailable");
    auto pos = lo_tell64(state_->db.get(), descriptor_);
    if (pos < 0)
        return detail::native_error(state_->db.get(), nullptr, "lo_tell");
    return pos;
}

result<void> large_object::truncate(std::int64_t size)
{
    if (!available() || access_ == object_access::read || size < 0)
        return detail::failure("lo_truncate", "object unavailable or invalid size");
    if (lo_truncate64(state_->db.get(), descriptor_, size) < 0)
        return detail::native_error(state_->db.get(), nullptr, "lo_truncate");
    return {};
}

} // namespace refql::postgres
