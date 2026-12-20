#include <refql/sqlite/schema.hpp>

#include "identifier.hpp"
#include "rowid.hpp"

namespace refql::sqlite {

namespace {

// Use the same checked, owning record decoder as application queries. Every
// inspection query binds the table name as data, including names with quotes.
template<mappable_record T>
result<std::vector<T>> inspect(connection& db, std::string_view sql, std::string_view table)
{
    auto stmt = db.prepare(sql);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    if (auto bound = stmt->bind(1, table); !bound)
        return std::unexpected(std::move(bound.error()));

    refql::detail::record_decoder<T> decoder;
    std::vector<T> rows;
    for (;;) {
        auto row = stmt->step();
        if (!row)
            return std::unexpected(std::move(row.error()));
        if (!row->has_value())
            return rows;
        auto decoded = decoder.decode(**row);
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        rows.push_back(std::move(*decoded));
    }
}

struct table_info
{
    std::string type;
    bool wr;
    bool strict;
    bool enforced;
};

struct column_info
{
    std::string name;
    std::string declared;
    bool required;
    int pk;
    bool has_default;
    int hidden;
};

struct index_info
{
    std::string name;
    std::string origin;
    bool is_unique;
    bool partial;
    int width;
    std::optional<std::string> field;
    bool descending;
    std::optional<std::string> collation;

    bool supported() const
    {
        return width == 1 && !partial && field && !descending && collation == "BINARY";
    }
};

struct foreign_info
{
    std::string field;
    std::string parent;
    std::optional<std::string> target;
    std::string on_delete;
    std::string on_update;
    int width;
};

using issue = schema_issue_kind;

// SQLite applies the affinity tests in this order, e.g. FLOATING POINT
// has INTEGER affinity because the type contains INT.
std::string_view affinity(std::string_view type)
{
    if (type.contains("INT"))
        return "INTEGER";
    if (type.contains("CHAR") || type.contains("CLOB") || type.contains("TEXT"))
        return "TEXT";
    if (type.empty() || type.contains("BLOB"))
        return "BLOB";
    if (type.contains("REAL") || type.contains("FLOA") || type.contains("DOUB"))
        return "REAL";
    return "NUMERIC";
}

void compare_columns(schema_report& report, std::span<const column_metadata> columns,
                     std::span<const std::string_view> types,
                     const std::vector<column_info>& actual, validation_mode mode)
{
    auto& issues = report.issues;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        const auto& expected = columns[i];
        const auto found = std::ranges::find(actual, expected.name, &column_info::name);
        if (found == actual.end()) {
            issues.push_back({issue::missing_column, std::string(expected.name),
                              std::string(types[i]), "missing"});
            continue;
        }
        const auto& field = *found;
        // Never accept INTEGER PRIMARY KEY as an alias for a caller-supplied INT key.
        const bool same_affinity = mode == validation_mode::compatible
            && !expected.primary_key && affinity(types[i]) == affinity(field.declared);
        if (types[i] != field.declared && !same_affinity)
            issues.push_back({issue::type_mismatch, field.name, std::string(types[i]), field.declared});
        // INTEGER PRIMARY KEY is implicitly non-null even without explicit NOT NULL.
        if (expected.nullable == field.required && !(expected.generated
                && detail::integer_primary_key(field.declared, field.pk)))
            issues.push_back({issue::nullability_mismatch, field.name,
                              expected.nullable ? "nullable" : "NOT NULL",
                              field.required ? "NOT NULL" : "nullable"});
        if (field.pk != static_cast<int>(expected.primary_key))
            issues.push_back({issue::primary_key_mismatch, field.name,
                              expected.primary_key ? "1" : "0", std::to_string(field.pk)});
    }
    for (const auto& field : actual) {
        if (field.hidden)
            issues.push_back({issue::unsupported_definition, field.name, "ordinary column",
                              "hidden or generated column"});
        const bool known = std::ranges::contains(columns, field.name, &column_metadata::name);
        if (!known && (mode == validation_mode::exact || field.required || field.pk))
            issues.push_back({issue::unexpected_column, field.name, "absent", field.declared});
        if (field.has_default && (known || mode == validation_mode::exact))
            issues.push_back({issue::unsupported_definition, field.name, "no default", "DEFAULT"});
    }
}

void compare_indexes(schema_report& report, std::span<const column_metadata> columns,
                     const std::vector<index_info>& indexes, validation_mode mode)
{
    auto& issues = report.issues;
    for (const auto& index : indexes) {
        if (!index.supported()) {
            issues.push_back({issue::unsupported_definition, index.field.value_or(""),
                              "single ascending BINARY column index", index.name});
            continue;
        }
        if (index.origin == "pk")
            continue;
        if (!std::ranges::contains(columns, *index.field, &column_metadata::name)
            && (index.is_unique || mode == validation_mode::exact))
            issues.push_back({issue::unexpected_index, *index.field, "absent", index.name});
    }

    for (const auto& field : columns) {
        int unique_count = 0;
        int index_count = 0;
        for (const auto& index : indexes) {
            if (index.origin == "pk" || index.field != field.name || !index.supported())
                continue;
            if (index.is_unique)
                ++unique_count;
            else
                ++index_count;
        }
        if (unique_count != static_cast<int>(field.unique))
            issues.push_back({issue::unique_mismatch, std::string(field.name),
                              field.unique ? "1" : "0", std::to_string(unique_count)});
        if (field.indexed && !index_count)
            issues.push_back({issue::missing_index, std::string(field.name), "1", "0"});
        if (mode == validation_mode::exact && index_count > static_cast<int>(field.indexed))
            issues.push_back({issue::unexpected_index, std::string(field.name),
                              field.indexed ? "1" : "0", std::to_string(index_count)});
    }
}

std::string describe_reference(std::string_view parent, std::string_view target,
                               std::string_view on_delete, std::string_view on_update)
{
    return detail::quote_identifier(parent) + "(" + detail::quote_identifier(target) + ") ON DELETE "
           + std::string(on_delete) + " ON UPDATE " + std::string(on_update);
}

void compare_references(schema_report& report, std::span<const column_metadata> columns,
                        const std::vector<foreign_info>& actual, bool enforced)
{
    if (!enforced && (!actual.empty() || std::ranges::any_of(columns, [](const auto& field) {
            return field.reference.has_value();
        })))
        report.issues.push_back({issue::enforcement_disabled, "", "foreign_keys ON", "OFF"});

    for (const auto& field : columns) {
        if (!field.reference)
            continue;
        const auto& fk = *field.reference;
        const auto expected = describe_reference(fk.table, fk.column, detail::action_sql(fk.on_delete),
                                                 detail::action_sql(fk.on_update));
        const auto found = std::ranges::find(actual, field.name, &foreign_info::field);
        if (found == actual.end()) {
            report.issues.push_back({issue::foreign_key_mismatch, std::string(field.name),
                                     expected, "missing"});
            continue;
        }
        if (found->parent != fk.table || found->target != fk.column
            || found->on_delete != detail::action_sql(fk.on_delete)
            || found->on_update != detail::action_sql(fk.on_update))
            report.issues.push_back({issue::foreign_key_mismatch, found->field, expected,
                describe_reference(found->parent, found->target.value_or(""),
                                   found->on_delete, found->on_update)});
    }

    for (const auto& fk : actual) {
        const auto field = std::ranges::find(columns, fk.field, &column_metadata::name);
        if (fk.width != 1 || std::ranges::count(actual, fk.field, &foreign_info::field) > 1)
            report.issues.push_back({issue::unsupported_definition, fk.field,
                                     "one single-column reference", "composite or multiple references"});
        if (field == columns.end() || !field->reference)
            report.issues.push_back({issue::foreign_key_mismatch, fk.field, "absent",
                describe_reference(fk.parent, fk.target.value_or(""), fk.on_delete, fk.on_update)});
    }
}

} // namespace

result<schema_report> execute_validate_table(connection& db, table_definition definition,
                                             validation_mode mode)
{
    const auto table = definition.name;
    const auto columns = definition.columns;
    const auto types = definition.types;
    schema_report report{std::string(table), {}};
    auto tables = inspect<table_info>(db, R"(
        SELECT type, wr, strict, (SELECT foreign_keys FROM pragma_foreign_keys) AS enforced
        FROM pragma_table_list WHERE schema = 'main' AND name = ? COLLATE NOCASE
    )", table);
    if (!tables)
        return std::unexpected(std::move(tables.error()));
    if (tables->empty()) {
        report.issues.push_back({issue::missing_table, "", "table", "missing"});
        return report;
    }
    const auto& info = tables->front();
    if (!detail::ordinary_table(info.type, info.wr, info.strict)) {
        report.issues.push_back({issue::unsupported_definition, "", "ordinary table",
                                 info.wr ? "WITHOUT ROWID" : info.strict ? "STRICT" : info.type});
        return report;
    }

    auto fields = inspect<column_info>(db, R"(
        SELECT name, upper(type) AS declared, "notnull" AS required, pk,
               dflt_value IS NOT NULL AS has_default, hidden
        FROM pragma_table_xinfo(?, 'main') ORDER BY cid
    )", table);
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    compare_columns(report, columns, types, *fields, mode);

    auto indexes = inspect<index_info>(db, R"(
        SELECT i.name, i.origin, i."unique" AS is_unique, i.partial,
               count(*) AS width, min(x.name) AS field, max(x."desc") AS descending,
               min(x.coll) AS collation
        FROM pragma_index_list(?, 'main') i JOIN pragma_index_xinfo(i.name, 'main') x
        WHERE x.key = 1 GROUP BY i.name, i.origin, i."unique", i.partial
    )", table);
    if (!indexes)
        return std::unexpected(std::move(indexes.error()));
    compare_indexes(report, columns, *indexes, mode);
    // INTEGER PRIMARY KEY DESC has a separate index and cannot generate rowids.
    if (std::ranges::contains(*indexes, std::string_view{"pk"}, &index_info::origin)) {
        for (const auto& column : columns)
            if (column.generated)
                report.issues.push_back({issue::primary_key_mismatch, std::string(column.name),
                                         "rowid alias", "separate primary key index"});
    }

    auto references = inspect<foreign_info>(db, R"(
        SELECT "from" AS field, "table" AS parent, "to" AS target,
               on_delete, on_update, count(*) OVER (PARTITION BY id) AS width
        FROM pragma_foreign_key_list(?, 'main')
    )", table);
    if (!references)
        return std::unexpected(std::move(references.error()));
    compare_references(report, columns, *references, info.enforced);
    return report;
}

} // namespace refql::sqlite
