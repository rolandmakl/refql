#include "identifier.hpp"
#include "inspect.hpp"
#include <refql/postgres/parser.hpp>
#include "../sql/inspection.hpp"

namespace refql::postgres {

result<std::vector<std::string>> execute_list_relations(connection& db, relation_kind kind)
{
    parameter_list params;
    if (auto bound = bind_value(params, 1, kind == relation_kind::view); !bound)
        return refql::unexpected(std::move(bound.error()));
    if (auto bound = bind_value(params, 2, std::string(db.schema())); !bound)
        return refql::unexpected(std::move(bound.error()));
    return detail::catalog_rows<sql::relation_name>(db, params, R"(
        SELECT t.relname::text AS name
        FROM pg_catalog.pg_class t JOIN pg_catalog.pg_namespace n ON n.oid = t.relnamespace
        WHERE n.nspname::text = $2 AND t.relkind IN ('r', 'p', 'f', 'v', 'm')
              AND (t.relkind IN ('v', 'm')) = $1 ORDER BY t.relname
    )").transform(sql::names);
}

result<std::optional<relation_kind>> execute_relation_kind(connection& db, std::string_view name)
{
    return detail::inspect<sql::relation_type>(db, R"(
        SELECT relkind IN ('v', 'm') AS is_view FROM tab WHERE relkind IN ('r', 'p', 'f', 'v', 'm')
    )", name).transform(sql::kind);
}

result<std::vector<inspected_column>> execute_inspect_columns(connection& db, std::string_view name)
{
    return detail::inspect<inspected_column>(db, R"(
        SELECT a.attname::text AS name, row_number() OVER (ORDER BY a.attnum)::int AS position,
               pg_catalog.format_type(a.atttypid, a.atttypmod) AS declared_type,
               CASE WHEN tab.relkind NOT IN ('v', 'm') THEN NOT a.attnotnull END AS nullable,
               CASE WHEN a.attgenerated = '' THEN pg_catalog.pg_get_expr(d.adbin, d.adrelid) END
                    AS default_expression,
               a.attgenerated <> '' OR a.attidentity <> '' AS generated,
               coalesce(array_position(k.conkey, a.attnum), 0) AS primary_key_position
        FROM tab JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid
        LEFT JOIN pg_catalog.pg_attrdef d ON d.adrelid = tab.oid AND d.adnum = a.attnum
        LEFT JOIN pg_catalog.pg_constraint k ON k.conrelid = tab.oid AND k.contype = 'p'
        WHERE a.attnum > 0 AND NOT a.attisdropped ORDER BY a.attnum
    )", name);
}

result<std::vector<inspected_check>> execute_inspect_checks(connection& db, std::string_view name)
{
    struct entry { std::string name, predicate; bool validated; };
    return detail::inspect<entry>(db, R"(
        SELECT c.conname::text AS name, pg_catalog.pg_get_expr(c.conbin, c.conrelid) AS predicate,
               c.convalidated AS validated
        FROM tab JOIN pg_catalog.pg_constraint c ON c.conrelid = tab.oid
        WHERE c.contype = 'c' ORDER BY c.conname
    )", name).transform([](auto rows) {
        std::vector<inspected_check> checks;
        checks.reserve(rows.size());
        for (auto& row : rows)
            checks.push_back({std::move(row.name), parse_expression(row.predicate), row.validated});
        return checks;
    });
}

result<std::vector<inspected_index>> execute_inspect_indexes(connection& db, std::string_view name)
{
    return detail::inspect<sql::index_row>(db, R"(
        SELECT idx.relname::text AS name, i.indisunique AS unique_key, i.indisprimary AS pk,
               i.indpred IS NOT NULL AS partial, a.attname::text AS column_name,
               CASE WHEN m.amname = 'btree' THEN (i.indoption[k.pos] & 1) <> 0 END AS descending,
               CASE WHEN m.amname = 'btree' THEN (i.indoption[k.pos] & 2) <> 0 END AS nulls_first,
               (m.amname = 'btree' AND i.indisvalid AND i.indimmediate AND NOT i.indnullsnotdistinct
                AND i.indnatts = i.indnkeyatts AND i.indoption[k.pos] BETWEEN 0 AND 3
                AND op.opcdefault AND i.indcollation[k.pos] = coalesce(a.attcollation, typ.typcollation)) AS supported,
               CASE WHEN i.indkey[k.pos] = 0 THEN pg_catalog.pg_get_indexdef(i.indexrelid, k.pos+1, false) END AS expression,
               CASE WHEN k.pos = 0 THEN pg_catalog.pg_get_expr(i.indpred, i.indrelid) END AS predicate
        FROM tab JOIN pg_catalog.pg_index i ON i.indrelid = tab.oid
        JOIN pg_catalog.pg_class idx ON idx.oid = i.indexrelid
        JOIN pg_catalog.pg_am m ON m.oid = idx.relam
        CROSS JOIN LATERAL pg_catalog.generate_series(0, i.indnkeyatts - 1) k(pos)
        JOIN pg_catalog.pg_opclass op ON op.oid = i.indclass[k.pos]
        JOIN pg_catalog.pg_attribute key ON key.attrelid = idx.oid AND key.attnum = k.pos + 1
        JOIN pg_catalog.pg_type typ ON typ.oid = key.atttypid
        LEFT JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid AND a.attnum = i.indkey[k.pos]
        ORDER BY idx.relname, k.pos
    )", name).transform([](auto rows) { return sql::indexes(std::move(rows), [](auto s) { return parse_expression(s); }); });
}

result<std::vector<inspected_foreign_key>> execute_inspect_foreign_keys(connection& db, std::string_view name)
{
    return detail::inspect<sql::reference_row>(db, R"(
        SELECT c.conname::text AS name, k.pos AS position, a.attname::text AS field,
               p.relname::text AS parent, b.attname::text AS target,
               c.confdeltype::text AS on_delete, c.confupdtype::text AS on_update
        FROM tab JOIN pg_catalog.pg_constraint c ON c.conrelid = tab.oid
        JOIN pg_catalog.pg_class p ON p.oid = c.confrelid
        CROSS JOIN LATERAL pg_catalog.generate_subscripts(c.conkey, 1) k(pos)
        JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid AND a.attnum = c.conkey[k.pos]
        JOIN pg_catalog.pg_attribute b ON b.attrelid = p.oid AND b.attnum = c.confkey[k.pos]
        WHERE c.contype = 'f' ORDER BY c.conname, k.pos
    )", name).and_then(sql::foreign_keys);
}

result<schema_report> execute_validate_view(connection& db, table_definition view, validation_mode mode)
{
    // Compare binary OIDs, including for aliases and timestamp precision.
    // The catalog's display spelling is only for the diagnostic.
    struct view_column
    {
        std::string name;
        int type_id;
        std::optional<std::string> declared_type;
        std::optional<bool> nullable;
    };
    return detail::inspect<view_column>(db, R"(
        SELECT a.attname::text AS name, a.atttypid::int AS type_id,
               pg_catalog.format_type(a.atttypid, a.atttypmod) AS declared_type,
               NULL::boolean AS nullable
        FROM tab JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid
        WHERE a.attnum > 0 AND NOT a.attisdropped ORDER BY a.attnum
    )", view.name).transform([&](const auto& columns) {
        return sql::compare_view(view, mode, columns, detail::type_name, [](auto type, const auto& field) {
            return type == static_cast<data_type>(field.type_id);
        });
    });
}

} // namespace refql::postgres
