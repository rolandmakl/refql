#include <refql/sqlite/codec.hpp>

#include "state.hpp"

namespace refql::sqlite::detail {

std::unexpected<error> failure(int code, const char* operation, const char* message)
{
    return std::unexpected(
        error{
            .code = code & 0xff,
            .extended_code = code,
            .message = message,
            .operation = operation
        });
}

std::unexpected<error> native_error(sqlite3* db, int code, const char* operation)
{
    if (db && sqlite3_extended_errcode(db) == code)
        return failure(code, operation, sqlite3_errmsg(db));
    return failure(code, operation, sqlite3_errstr(code));
}

result<void> check(sqlite3* db, int code, const char* operation)
{
    if (code != SQLITE_OK)
        return native_error(db, code, operation);
    return {};
}

} // namespace refql::sqlite::detail

namespace refql::sqlite {

std::unexpected<error> codec_error(std::string message)
{
    return std::unexpected(error{
        .code = SQLITE_MISMATCH,
        .extended_code = SQLITE_MISMATCH,
        .message = std::move(message),
        .operation = "codec"
    });
}

} // namespace refql::sqlite
