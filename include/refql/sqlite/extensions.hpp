#ifndef REFQL_SQLITE_EXTENSIONS_H
#define REFQL_SQLITE_EXTENSIONS_H

#include <refql/sqlite/functions.hpp>

struct sqlite3_module;

namespace refql::sqlite {

struct capabilities
{
    bool fts5, json, jsonb, serialization, modules, extension_loading;
};

[[nodiscard]] result<capabilities> features(connection&);

struct search_hit
{
    std::int64_t rowid;
    double rank;
};

[[nodiscard]] result<void> create_fts5(connection&, std::string_view table,
                                       std::span<const std::string_view> columns);
[[nodiscard]] result<std::vector<search_hit>> search_fts5(connection&, std::string_view table,
                                                         std::string_view match, int limit);

using json_input = std::variant<std::string_view, std::span<const std::byte>>;
[[nodiscard]] result<bool> json_valid(connection&, std::string_view);
[[nodiscard]] result<std::string> json(connection&, json_input);
[[nodiscard]] result<std::vector<std::byte>> jsonb(connection&, json_input);
[[nodiscard]] result<sql_value> json_extract(connection&, json_input, std::string_view path);

/// Trusted native code only. Does not enable loading extensions from SQL.
[[nodiscard]] result<void> load_extension(connection&, std::string_view path);
/// SQLite receives a copy of the method table. In xCreate/xConnect use
/// module_data(pAux) to retrieve the optional application context.
[[nodiscard]] result<void> register_module(connection&, std::string_view name, const sqlite3_module&,
                                           std::shared_ptr<void> context = {});
[[nodiscard]] void* module_data(void* auxiliary) noexcept;

} // namespace refql::sqlite

#endif // REFQL_SQLITE_EXTENSIONS_H
