#include "inspect.hpp"
#include "../sql/inspection.hpp"

namespace refql::sqlite {

result<std::vector<std::string>> execute_list_relations(connection& db, relation_kind kind)
{
    return detail::inspect<sql::relation_name>(db, R"(
        SELECT name FROM main.pragma_table_list WHERE schema = 'main'
            AND name NOT GLOB 'sqlite_*' AND type IN ('view', 'table', 'virtual')
            AND (type = 'view') = (? = 'view') ORDER BY name
    )", kind == relation_kind::view ? "view" : "table").transform(sql::names);
}

result<std::optional<relation_kind>> execute_relation_kind(connection& db, std::string_view name)
{
    return detail::inspect<sql::relation_type>(db, R"(
        SELECT type = 'view' AS is_view FROM main.pragma_table_list WHERE schema = 'main'
            AND type IN ('view', 'table', 'virtual') AND name = ? COLLATE NOCASE
    )", name).transform(sql::kind);
}

result<std::vector<inspected_column>> execute_inspect_columns(connection& db, std::string_view name)
{
    return detail::inspect<inspected_column>(db, R"(
        WITH fields AS (
            SELECT x.*, t.type = 'view' AS is_view,
                   x.pk = 1 AND upper(x.type) = 'INTEGER' AND NOT EXISTS (
                       SELECT 1 FROM main.pragma_index_list(?1, 'main') WHERE origin = 'pk'
                   ) AS rowid_alias
            FROM main.pragma_table_xinfo(?1, 'main') x CROSS JOIN main.pragma_table_list t
            WHERE t.schema = 'main' AND t.name = ?1 COLLATE NOCASE AND x.hidden <> 1
        )
        SELECT name, row_number() OVER (ORDER BY cid) AS position,
               nullif(type, '') AS declared_type,
               CASE WHEN NOT is_view THEN NOT ("notnull" OR rowid_alias) END AS nullable,
               dflt_value AS default_expression, hidden IN (2, 3) OR rowid_alias AS generated,
               pk AS primary_key_position
        FROM fields ORDER BY cid
    )", name);
}

result<std::vector<inspected_index>> execute_inspect_indexes(connection& db, std::string_view name)
{
    return detail::inspect<sql::index_row>(db, R"(
        SELECT i.name, i."unique" AS unique_key, i.origin = 'pk' AS pk, i.partial,
               x.name AS column_name, x."desc" AS descending, NOT x."desc" AS nulls_first
        FROM main.pragma_index_list(?, 'main') i JOIN main.pragma_index_xinfo(i.name, 'main') x
        WHERE x.key = 1 ORDER BY i.name, x.seqno
    )", name).transform(sql::indexes);
}

result<std::vector<inspected_foreign_key>> execute_inspect_foreign_keys(connection& db, std::string_view name)
{
    return detail::inspect<sql::reference_row>(db, R"(
        SELECT NULL AS name, seq + 1 AS position, "from" AS field, "table" AS parent,
               "to" AS target, on_delete, on_update
        FROM main.pragma_foreign_key_list(?, 'main') ORDER BY id, seq
    )", name).and_then(sql::foreign_keys);
}

result<schema_report> execute_validate_view(connection& db, table_definition view, validation_mode mode)
{
    return execute_inspect_columns(db, view.name).transform([&](const auto& columns) {
        return sql::compare_view(view, mode, columns, std::identity{}, [](auto expected, const auto& column) {
            auto actual = *column.declared_type;
            for (auto& c : actual)
                if (c >= 'a' && c <= 'z')
                    c -= 'a' - 'A';
            // INT keys and INTEGER fields have the same read representation.
            return detail::affinity(expected) == detail::affinity(actual);
        });
    });
}

} // namespace refql::sqlite
