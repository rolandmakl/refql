#ifndef REFQL_POSTGRES_LARGE_OBJECT_H
#define REFQL_POSTGRES_LARGE_OBJECT_H

#include <refql/postgres/connection.hpp>
#include <span>

namespace refql::postgres {

using object_id = std::uint32_t;
enum class object_access { read, write, read_write };
enum class seek_origin { begin, current, end };

/// Reserves the transaction's session until close. Destruction closes the descriptor,
/// leaving the persistent object in the database.
class large_object
{
    std::shared_ptr<detail::connection_state> state_;
    int descriptor_;
    object_access access_;
    large_object(std::shared_ptr<detail::connection_state>, int, object_access);
    friend result<large_object> open_large_object(connection&, object_id, object_access);
    [[nodiscard]] bool available() const noexcept;
    int release() noexcept;

public:
    REFQL_COPY_PROTECTOR(large_object);
    large_object(large_object&&) noexcept = default;
    large_object& operator=(large_object&&) = delete;
    ~large_object();
    [[nodiscard]] result<std::size_t> read(std::span<std::byte>);
    [[nodiscard]] result<std::size_t> write(std::span<const std::byte>);
    [[nodiscard]] result<std::int64_t> seek(std::int64_t, seek_origin = seek_origin::begin);
    [[nodiscard]] result<std::int64_t> tell() const;
    [[nodiscard]] result<void> truncate(std::int64_t);
    [[nodiscard]] result<void> close();
};

[[nodiscard]] result<object_id> create_large_object(connection&);
[[nodiscard]] result<large_object> open_large_object(connection&, object_id, object_access = object_access::read);
[[nodiscard]] result<void> unlink_large_object(connection&, object_id);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_LARGE_OBJECT_H
