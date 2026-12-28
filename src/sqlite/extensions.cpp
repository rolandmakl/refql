#include <refql/sqlite/extensions.hpp>
#include "identifier.hpp"
#include "session.hpp"

#include <cmath>

namespace refql::sqlite {

result<capabilities> features(connection& db)
{
    capabilities flags{};
#if defined(REFQL_HAVE_SERIALIZE) && defined(REFQL_HAVE_DESERIALIZE)
    flags.serialization = true;
#endif
#ifdef REFQL_HAVE_CREATE_MODULE_V2
    flags.modules = true;
#endif
#ifdef REFQL_HAVE_LOAD_EXTENSION
    flags.extension_loading = true;
#endif
    // Unknown PRAGMAs return no rows, including on reduced SQLite builds.
    auto scan = [&](const char* sql, auto found) -> result<void> {
        auto stmt = db.prepare(sql);
        if (!stmt)
            return refql::unexpected(stmt.error());
        return detail::rows(*stmt, [&](const row_view& row) -> result<void> {
            auto name = row.text(0);
            if (!name)
                return refql::unexpected(name.error());
            found(*name);
            return {};
        });
    };
    auto modules = scan("PRAGMA module_list", [&](auto name) { flags.fts5 |= name == "fts5"; });
    if (!modules)
        return refql::unexpected(modules.error());
    auto functions = scan("PRAGMA function_list", [&](auto name) {
        flags.json |= name == "json";
        flags.jsonb |= name == "jsonb";
    });
    if (!functions)
        return refql::unexpected(functions.error());
    return flags;
}

result<void> create_fts5(connection& db, std::string_view table, std::span<const std::string_view> columns)
{
    if (!detail::valid_name(table) || columns.empty())
        return detail::failure(SQLITE_MISUSE, "fts5", "missing table or columns");
    std::string sql = "CREATE VIRTUAL TABLE main." + detail::quote_identifier(table) + " USING fts5(";
    bool first = true;
    for (auto column : columns) {
        if (!detail::valid_name(column))
            return detail::failure(SQLITE_MISUSE, "fts5", "invalid column");
        if (!first)
            sql += ", ";
        sql += detail::quote_identifier(column);
        first = false;
    }
    return db.execute(sql + ")");
}

result<std::vector<search_hit>> search_fts5(connection& db, std::string_view table, std::string_view match, int limit)
{
    if (!detail::valid_name(table) || limit < 0 || match.find('\0') != match.npos)
        return detail::failure(SQLITE_MISUSE, "fts5", "invalid table, expression or limit");
    auto stmt = db.prepare("SELECT rowid, rank FROM main." + detail::quote_identifier(table)
                           + "(?) ORDER BY rank, rowid LIMIT ?");
    if (!stmt)
        return refql::unexpected(stmt.error());
    if (auto bound = stmt->bind(1, match); !bound)
        return refql::unexpected(bound.error());
    if (auto bound = stmt->bind(2, limit); !bound)
        return refql::unexpected(bound.error());
    std::vector<search_hit> hits;
    auto status = detail::rows(*stmt, [&](const row_view& row) -> result<void> {
        auto id = row.integer(0);
        auto rank = row.real(1);
        if (!id || !rank)
            return detail::failure(SQLITE_MISMATCH, "fts5", "unexpected search result");
        hits.push_back({*id, *rank});
        return {};
    });
    if (!status)
        return refql::unexpected(status.error());
    return hits;
}

namespace {

result<sql_value> read_value(const row_view& row)
{
    auto type = row.column_type(0);
    if (!type)
        return refql::unexpected(type.error());
    switch (*type) {
    case storage_class::null: return sql_value{};
    case storage_class::integer: {
        auto n = row.integer(0);
        if (!n)
            return refql::unexpected(n.error());
        return sql_value{*n};
    }
    case storage_class::real: {
        auto n = row.real(0);
        if (!n)
            return refql::unexpected(n.error());
        if (!std::isfinite(*n))
            return detail::failure(SQLITE_RANGE, "json", "non-finite JSON number");
        return sql_value{*n};
    }
    case storage_class::text: {
        auto text = row.text(0);
        if (!text)
            return refql::unexpected(text.error());
        return sql_value{std::string(*text)};
    }
    case storage_class::blob: {
        auto data = row.blob(0);
        if (!data)
            return refql::unexpected(data.error());
        return sql_value{std::vector<std::byte>(data->begin(), data->end())};
    }
    }
    return detail::failure(SQLITE_MISMATCH, "json", "unexpected storage class");
}

result<sql_value> convert(connection& db, const char* sql, json_input input,
                          std::optional<std::string_view> path = {})
{
    if (auto text = std::get_if<std::string_view>(&input); text && text->find('\0') != text->npos)
        return detail::failure(SQLITE_MISUSE, "json", "embedded NUL in JSON");
    if (path && path->find('\0') != path->npos)
        return detail::failure(SQLITE_MISUSE, "json", "embedded NUL in JSON path");
    auto stmt = db.prepare(sql);
    if (!stmt)
        return refql::unexpected(stmt.error());
    auto bound = std::visit([&](auto value) { return stmt->bind(1, value); }, input);
    if (!bound)
        return refql::unexpected(bound.error());
    if (path) {
        if (auto status = stmt->bind(2, *path); !status)
            return refql::unexpected(status.error());
    }
    return detail::scalar<sql_value>(*stmt, read_value);
}

template<class T>
result<T> converted(result<sql_value> result)
{
    if (!result)
        return refql::unexpected(result.error());
    auto value = std::get_if<T>(&*result);
    if (!value)
        return detail::failure(SQLITE_MISMATCH, "json", "unexpected result type");
    return std::move(*value);
}

struct module_owner
{
    sqlite3_module methods;
    std::shared_ptr<void> context;
};

} // namespace

result<bool> json_valid(connection& db, std::string_view input)
{
    auto valid = converted<std::int64_t>(convert(db, "SELECT json_valid(?)", input));
    if (!valid)
        return refql::unexpected(valid.error());
    return *valid != 0;
}

result<std::string> json(connection& db, json_input input)
{
    return converted<std::string>(convert(db, "SELECT json(?)", input));
}

result<std::vector<std::byte>> jsonb(connection& db, json_input input)
{
    return converted<std::vector<std::byte>>(convert(db, "SELECT jsonb(?)", input));
}

result<sql_value> json_extract(connection& db, json_input input, std::string_view path)
{
    return convert(db, "SELECT json_extract(?, ?)", input, path);
}

result<void> load_extension(connection& db, std::string_view path)
{
#ifdef REFQL_HAVE_LOAD_EXTENSION
    auto raw = detail::session::get(db, "load_extension");
    if (!raw)
        return refql::unexpected(raw.error());
    if (!detail::valid_name(path))
        return detail::failure(SQLITE_MISUSE, "load_extension", "invalid extension path");
    std::string file(path);
    int prior = 0;
    int rc = sqlite3_db_config(*raw, SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, -1, &prior);
    if (rc != SQLITE_OK)
        return detail::native_error(*raw, rc, "load_extension");
    rc = sqlite3_db_config(*raw, SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, 1, nullptr);
    if (rc != SQLITE_OK)
        return detail::native_error(*raw, rc, "load_extension");
    char* message = nullptr;
    rc = sqlite3_load_extension(*raw, file.c_str(), nullptr, &message);
    if (rc == SQLITE_OK)
        detail::session::state(db)->persistent_callbacks = true;
    int restored = sqlite3_db_config(*raw, SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, prior, nullptr);
    std::unique_ptr<char, decltype(&sqlite3_free)> cleanup(message, sqlite3_free);
    if (restored != SQLITE_OK)
        return detail::native_error(*raw, restored, "restore extension setting");
    if (rc != SQLITE_OK && message)
        return detail::failure(rc, "load_extension", message);
    return detail::check(*raw, rc, "load_extension");
#else
    (void)db;
    (void)path;
    return detail::failure(SQLITE_ERROR, "load_extension", "extension loading unavailable");
#endif
}

result<void> register_module(connection& db, std::string_view name, const sqlite3_module& module,
                             std::shared_ptr<void> context)
{
#ifdef REFQL_HAVE_CREATE_MODULE_V2
    auto raw = detail::session::get(db, "register_module");
    if (!raw)
        return refql::unexpected(raw.error());
    if (!detail::valid_name(name) || !module.xConnect || !module.xBestIndex || !module.xDisconnect
        || !module.xOpen || !module.xClose || !module.xFilter || !module.xNext || !module.xEof
        || !module.xColumn || !module.xRowid || (module.xCreate && !module.xDestroy))
        return detail::failure(SQLITE_MISUSE, "register_module", "invalid module or name");
    std::string key(name);
    auto owner = new module_owner{module, std::move(context)};
    int rc = sqlite3_create_module_v2(*raw, key.c_str(), &owner->methods, owner,
        [](void* data) { delete static_cast<module_owner*>(data); });
    if (rc == SQLITE_OK)
        detail::session::state(db)->persistent_callbacks = true;
    return detail::check(*raw, rc, "register_module");
#else
    (void)db;
    (void)name;
    (void)module;
    (void)context;
    return detail::failure(SQLITE_ERROR, "register_module", "modules unavailable");
#endif
}

void* module_data(void* auxiliary) noexcept
{
    return auxiliary ? static_cast<module_owner*>(auxiliary)->context.get() : nullptr;
}

} // namespace refql::sqlite
