#include "check.hpp"

#include <array>

using namespace refql::sqlite;
using test::require;
using namespace std::string_view_literals;

namespace {

// Eponymous, read-only virtual table exposing one integer from the module context.
struct table : sqlite3_vtab { int value; };
struct cursor : sqlite3_vtab_cursor { bool done; };

void module_test(connection& db)
{
    sqlite3_module module{};
    CHECK(!register_module(db, "single_number", module));
    module.iVersion = 1;
    module.xConnect = [](sqlite3* db, void* aux, int, const char* const*, sqlite3_vtab** out, char**) {
        int rc = sqlite3_declare_vtab(db, "CREATE TABLE x(number INTEGER)");
        if (rc != SQLITE_OK)
            return rc;
        auto t = new (std::nothrow) table{};
        if (!t)
            return SQLITE_NOMEM;
        t->value = *static_cast<int*>(module_data(aux));
        *out = t;
        return SQLITE_OK;
    };
    module.xDisconnect = [](sqlite3_vtab* t) { delete static_cast<table*>(t); return SQLITE_OK; };
    module.xBestIndex = [](sqlite3_vtab*, sqlite3_index_info*) { return SQLITE_OK; };
    module.xOpen = [](sqlite3_vtab*, sqlite3_vtab_cursor** out) {
        *out = new (std::nothrow) cursor{};
        return *out ? SQLITE_OK : SQLITE_NOMEM;
    };
    module.xClose = [](sqlite3_vtab_cursor* c) { delete static_cast<cursor*>(c); return SQLITE_OK; };
    module.xFilter = [](sqlite3_vtab_cursor* c, int, const char*, int, sqlite3_value**) {
        static_cast<cursor*>(c)->done = false;
        return SQLITE_OK;
    };
    module.xNext = [](sqlite3_vtab_cursor* c) { static_cast<cursor*>(c)->done = true; return SQLITE_OK; };
    module.xEof = [](sqlite3_vtab_cursor* c) -> int { return static_cast<cursor*>(c)->done; };
    module.xColumn = [](sqlite3_vtab_cursor* c, sqlite3_context* ctx, int) {
        sqlite3_result_int(ctx, static_cast<table*>(c->pVtab)->value);
        return SQLITE_OK;
    };
    module.xRowid = [](sqlite3_vtab_cursor*, sqlite3_int64* id) { *id = 1; return SQLITE_OK; };
    require(register_module(db, "single_number", module, std::make_shared<int>(17)));
}

} // namespace

int main(int argc, char** argv)
{
    auto db = require(connection::open(":memory:"));
    auto support = require(features(db));
    if (support.modules) {
        module_test(db);
        auto stmt = require(db.prepare("SELECT number FROM single_number"));
        CHECK(require(test::next(stmt).integer(0)) == 17);
    }
    if (support.extension_loading && argc == 2) {
        int was_enabled = 0, enabled = 0;
        CHECK(sqlite3_db_config(db.handle(), SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, -1, &was_enabled) == SQLITE_OK);
        CHECK(!load_extension(db, std::string(argv[1]) + ".missing"));
        require(load_extension(db, argv[1]));
        CHECK(sqlite3_db_config(db.handle(), SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, -1, &enabled) == SQLITE_OK);
        CHECK(was_enabled == enabled);
        auto stmt = require(db.prepare("SELECT extension_answer()"));
        CHECK(require(test::next(stmt).integer(0)) == 42);
    }
    if (support.json) {
        CHECK(require(json_valid(db, "[1]")) && !require(json_valid(db, "{")));
        CHECK(require(json(db, " [1, 2] ")) == "[1,2]");
        CHECK(std::get<std::int64_t>(require(json_extract(db, "[1,2]", "$[1]"))) == 2);
        CHECK(std::holds_alternative<std::monostate>(require(json_extract(db, "{}", "$.missing"))));
        CHECK(!json_extract(db, "{}", "bad") && !json(db, "{}\0x"sv));
        if (support.jsonb) {
            auto bytes = require(jsonb(db, "[3]"));
            CHECK(require(json(db, std::span<const std::byte>(bytes))) == "[3]");
        } else {
            CHECK(!jsonb(db, "[3]"));
        }
    }
    constexpr std::array columns{"body text"sv};
    CHECK(!create_fts5(db, "bad\0name"sv, columns));
    if (support.fts5) {
        require(create_fts5(db, "test docs", columns));
        require(db.execute("INSERT INTO [test docs] VALUES ('test one'), ('two'), ('test three')"));
        auto hits = require(search_fts5(db, "test docs", "test", 10));
        CHECK(hits.size() == 2 && hits[0].rowid == 1 && hits[1].rowid == 3);
        CHECK(require(search_fts5(db, "test docs", "test", 1)).size() == 1);
        CHECK(!search_fts5(db, "test docs", "test", -1));
        CHECK(!search_fts5(db, "test docs", "unterminated \"", 1));
    } else {
        CHECK(!create_fts5(db, "docs", columns));
    }
}
