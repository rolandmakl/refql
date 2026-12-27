#include <sqlite3ext.h>

SQLITE_EXTENSION_INIT1

extern "C" int sqlite3_extension_init(sqlite3* db, char**, const sqlite3_api_routines* api)
{
    SQLITE_EXTENSION_INIT2(api)
    return sqlite3_create_function(db, "extension_answer", 0, SQLITE_UTF8, nullptr,
        [](sqlite3_context* ctx, int, sqlite3_value**) { sqlite3_result_int(ctx, 42); }, nullptr, nullptr);
}
