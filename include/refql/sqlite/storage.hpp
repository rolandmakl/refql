#ifndef REFQL_SQLITE_STORAGE_H
#define REFQL_SQLITE_STORAGE_H

#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

struct backup_progress
{
    int remaining;
    int total;
};

/// The destination is exclusively reserved through finish() or destruction.
class backup
{
public:
    REFQL_COPY_PROTECTOR(backup);
    backup(backup&&) noexcept;
    backup& operator=(backup&&) noexcept;
    ~backup();

    [[nodiscard]] static result<backup> start(connection& source, connection& destination);
    [[nodiscard]] result<backup_progress> step(int pages);
    [[nodiscard]] bool done() const noexcept;
    [[nodiscard]] result<void> finish();

private:
    struct state;
    std::unique_ptr<state> state_;
    backup();
};

enum class blob_access { read_only, read_write };

class blob
{
public:
    REFQL_COPY_PROTECTOR(blob);
    blob(blob&&) noexcept;
    blob& operator=(blob&&) noexcept;
    ~blob();

    [[nodiscard]] result<int> size() const;
    [[nodiscard]] result<void> read(int offset, std::span<std::byte> bytes) const;
    [[nodiscard]] result<void> write(int offset, std::span<const std::byte> bytes);
    [[nodiscard]] result<void> reopen(std::int64_t rowid);
    [[nodiscard]] result<void> close();

private:
    struct state;
    std::unique_ptr<state> state_;
    blob();
    friend result<blob> open_blob(connection&, std::string_view, std::string_view, std::int64_t, blob_access);
};

[[nodiscard]] result<blob> open_blob(connection&, std::string_view table, std::string_view column,
                                    std::int64_t rowid, blob_access = blob_access::read_only);

[[nodiscard]] result<std::vector<std::byte>> serialize(connection&);
[[nodiscard]] result<connection> deserialize(std::span<const std::byte> image);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_STORAGE_H
