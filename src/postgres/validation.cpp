#include <refql/postgres/schema.hpp>
#include "identifier.hpp"
#include "inspect.hpp"
#include "../sql/indexes.hpp"
#include "column_expression.hpp"

namespace refql::postgres {
namespace {

using issue = schema_issue_kind;

struct relation
{
    std::string kind;
};

struct field
{
    std::string name;
    int type_id;
    std::string declared;
    bool required;
    std::string identity;
    bool has_expression;
    bool unsupported;
};

struct reference
{
    std::string id;
    int width;
    std::string column_name;
    std::string parent;
    std::string target;
    std::string on_delete;
    std::string on_update;
    bool supported;
    bool enabled;
};

using detail::inspect;

std::string action(std::string_view code)
{
    if (code == "r") return "RESTRICT";
    if (code == "c") return "CASCADE";
    if (code == "n") return "SET NULL";
    if (code == "d") return "SET DEFAULT";
    return "NO ACTION";
}

std::string describe(std::string_view parent, std::string_view target,
                     std::string_view on_delete, std::string_view on_update)
{
    return detail::quote_identifier(parent) + "(" + detail::quote_identifier(target)
         + ") ON DELETE " + std::string(on_delete) + " ON UPDATE " + std::string(on_update);
}

void compare(schema_report& report, table_definition table, validation_mode mode,
             const std::vector<field>& fields, const std::vector<sql::index_column>& indexes,
             const std::vector<reference>& refs)
{
    auto& issues = report.issues;
    const bool exact = mode == validation_mode::exact;
    auto known = [&](std::string_view name) {
        return std::ranges::contains(table.columns, name, &column_metadata::name);
    };
    for (const auto& f : fields) {
        if (!known(f.name) && (exact || (f.required && !f.has_expression)))
            issues.push_back({issue::unexpected_column, f.name, "absent", f.declared});
        if (f.unsupported)
            issues.push_back({issue::unsupported_definition, f.name, "plain column",
                              "modifier or nondefault collation"});
    }
    for (const auto& idx : indexes) {
        if (!known(idx.column_name) && (exact || idx.unique_key))
            issues.push_back({issue::unexpected_index, idx.column_name, "absent", idx.name});
    }
    for (const auto& fk : refs) {
        if (!fk.enabled)
            issues.push_back({issue::enforcement_disabled, fk.column_name, "enabled", "disabled"});
        if (!fk.supported)
            issues.push_back({issue::unsupported_definition, fk.column_name,
                              "validated single-column same-schema reference", fk.parent});
        if (!known(fk.column_name))
            issues.push_back({issue::foreign_key_mismatch, fk.column_name, "absent", fk.parent});
    }
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        const auto& col = table.columns[i];
        std::string name(col.name);
        auto f = std::ranges::find(fields, name, &field::name);
        std::string type(detail::type_name(table.types[i]));
        if (f == fields.end()) {
            issues.push_back({issue::missing_column, name, type, "absent"});
            continue;
        }
        if (static_cast<data_type>(f->type_id) != table.types[i])
            issues.push_back({issue::type_mismatch, name, type, f->declared});
        if (f->required == col.nullable)
            issues.push_back({issue::nullability_mismatch, name, col.nullable ? "nullable" : "NOT NULL",
                              f->required ? "NOT NULL" : "nullable"});
        if (f->identity != (col.generated ? "d" : ""))
            issues.push_back({issue::primary_key_mismatch, name, col.generated ? "identity by default" : "plain",
                              f->identity.empty() ? "plain" : f->identity == "a" ? "identity always" : "identity by default"});

        int pk = 0, unique = 0, plain = 0;
        for (const auto& idx : indexes)
            if (idx.column_name == name)
                ++(idx.pk ? pk : idx.unique_key ? unique : plain);
        auto check = [&](issue kind, bool expected, int actual) {
            if (expected != actual)
                issues.push_back({kind, name, expected ? "1" : "0", std::to_string(actual)});
        };
        check(issue::primary_key_mismatch, col.primary_key && table.key().size() == 1, pk);
        check(issue::unique_mismatch, col.unique, unique);
        if (!plain || exact)
            check(plain ? issue::unexpected_index : issue::missing_index, col.indexed, plain);

        std::string expected;
        if (auto* fk = col.constraint())
            expected = describe(fk->table, fk->column, detail::action_sql(fk->on_delete),
                                detail::action_sql(fk->on_update));
        std::string actual;
        for (const auto& fk : refs)
            if (fk.column_name == name)
                actual += describe(fk.parent, fk.target, action(fk.on_delete), action(fk.on_update));
        if (expected != actual)
            issues.push_back({issue::foreign_key_mismatch, name, expected, actual});
    }
}

} // namespace

result<schema_report> execute_validate_table(connection& db, table_definition table, validation_mode mode)
{
    schema_report report{std::string(table.name), {}};
    parameter_list params;
    if (auto bound = bind_value(params, 1, report.table); !bound)
        return refql::unexpected(std::move(bound.error()));
    if (auto bound = bind_value(params, 2, std::string(db.schema())); !bound)
        return refql::unexpected(std::move(bound.error()));
    auto tables = inspect<relation>(db, params, "SELECT relkind::text AS kind FROM tab");
    if (!tables)
        return refql::unexpected(std::move(tables.error()));
    if (tables->empty()) {
        report.issues.push_back({issue::missing_table, "", "table", "absent"});
        return report;
    }
    if (tables->front().kind != "r") {
        report.issues.push_back({issue::unsupported_definition, "", "ordinary table", tables->front().kind});
        return report;
    }

    auto fields = inspect<field>(db, params, R"(
        SELECT a.attname::text AS name, a.atttypid::int AS type_id,
               pg_catalog.format_type(a.atttypid, a.atttypmod) AS declared,
               a.attnotnull AS required, a.attidentity::text AS identity,
               (a.atthasdef OR a.attgenerated <> '') AS has_expression,
               (a.atttypmod <> -1
                OR a.attcollation <> t.typcollation) AS unsupported
        FROM tab JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid
        JOIN pg_catalog.pg_type t ON t.oid = a.atttypid
        WHERE a.attnum > 0 AND NOT a.attisdropped ORDER BY a.attnum)");
    if (!fields)
        return refql::unexpected(std::move(fields.error()));

    if (!table.expressions.empty() || std::ranges::any_of(*fields, &field::has_expression)) {
        if (auto valid = detail::column_expressions.validate(db, table, mode, report); !valid)
            return unexpected(std::move(valid.error()));
    }

    auto indexes = inspect<sql::index_column>(db, params, R"(
        SELECT idx.relname::text AS name, coalesce(a.attname::text, '') AS column_name,
               i.indisprimary AS pk, i.indisunique AS unique_key,
               (i.indisvalid AND i.indimmediate AND i.indnatts = i.indnkeyatts AND i.indpred IS NULL
                AND i.indexprs IS NULL AND NOT i.indnullsnotdistinct AND i.indoption[k.pos] BETWEEN 0 AND 3
                AND m.amname = 'btree' AND op.opcdefault AND i.indcollation[k.pos] = a.attcollation) AS supported,
               (i.indoption[k.pos] & 1) <> 0 AS descending, (i.indoption[k.pos] & 2) <> 0 AS nulls_first
        FROM tab JOIN pg_catalog.pg_index i ON i.indrelid = tab.oid
        JOIN pg_catalog.pg_class idx ON idx.oid = i.indexrelid
        JOIN pg_catalog.pg_am m ON m.oid = idx.relam
        CROSS JOIN LATERAL pg_catalog.generate_series(0, i.indnkeyatts - 1) k(pos)
        JOIN pg_catalog.pg_opclass op ON op.oid = i.indclass[k.pos]
        LEFT JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid AND a.attnum = i.indkey[k.pos]
        ORDER BY idx.relname, k.pos)");
    if (!indexes)
        return refql::unexpected(std::move(indexes.error()));

    auto refs = inspect<reference>(db, params, R"(
        SELECT c.conname::text AS id, cardinality(c.conkey) AS width,
               a.attname::text AS column_name, p.relname::text AS parent, b.attname::text AS target,
               c.confdeltype::text AS on_delete, c.confupdtype::text AS on_update,
               (n.nspname::text = $2 AND NOT c.condeferrable
                AND c.convalidated AND c.confmatchtype = 's') AS supported,
               (current_setting('session_replication_role') <> 'replica' AND NOT EXISTS
                  (SELECT FROM pg_catalog.pg_trigger g WHERE g.tgconstraint = c.oid
                   AND g.tgenabled NOT IN ('O', 'A'))) AS enabled
        FROM tab JOIN pg_catalog.pg_constraint c ON c.conrelid = tab.oid
        JOIN pg_catalog.pg_class p ON p.oid = c.confrelid
        JOIN pg_catalog.pg_namespace n ON n.oid = p.relnamespace
        CROSS JOIN LATERAL generate_subscripts(c.conkey, 1) k(pos)
        JOIN pg_catalog.pg_attribute a ON a.attrelid = tab.oid AND a.attnum = c.conkey[k.pos]
        JOIN pg_catalog.pg_attribute b ON b.attrelid = p.oid AND b.attnum = c.confkey[k.pos]
        WHERE c.contype = 'f' ORDER BY c.conname, k.pos)");
    if (!refs)
        return refql::unexpected(std::move(refs.error()));
    for (auto& fk : *refs) {
        if (fk.width == 1)
            continue;
        if (!fk.enabled)
            report.issues.push_back({issue::enforcement_disabled, fk.column_name, "enabled", "disabled"});
        if (!fk.supported)
            report.issues.push_back({issue::unsupported_definition, fk.column_name,
                                     "validated same-schema reference", fk.parent});
        fk.on_delete = action(fk.on_delete);
        fk.on_update = action(fk.on_update);
    }
    sql::compare_relationships(report, table, *refs);
    auto singles = sql::compare_indexes(report, table, mode, *indexes, true);
    compare(report, table, mode, *fields, singles, *refs);
    return report;
}

} // namespace refql::postgres
