#include <refql/sqlite/schema.hpp>

#include "identifier.hpp"
#include "inspect.hpp"
#include "../sql/schema_validation.hpp"
#include "rowid.hpp"
#include "column_expression.hpp"

namespace refql::sqlite {

namespace {

using detail::inspect;

struct table_info
{
    std::string type;
    bool wr;
    bool strict;
    bool enforced;
    bool ignored_checks;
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

struct foreign_info
{
    int id;
    std::string column_name;
    std::string parent;
    std::optional<std::string> target;
    std::string on_delete;
    std::string on_update;
    int width;
};

using issue = schema_issue_kind;

using detail::affinity;

void compare_columns(schema_report& report, table_metadata table,
                     std::span<const std::string_view> types,
                     const std::vector<column_info>& actual, validation_mode mode)
{
    auto columns = table.columns;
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
        auto keys = table.key();
        int position = expected.primary_key ? 1 + (std::ranges::find(keys, i) - keys.begin()) : 0;
        if (field.pk != position)
            issues.push_back({issue::primary_key_mismatch, field.name,
                              std::to_string(position), std::to_string(field.pk)});
    }
    for (const auto& field : actual) {
        if (field.hidden == 1 || (field.hidden && !std::ranges::contains(columns, field.name, &column_metadata::name)))
            issues.push_back({issue::unsupported_definition, field.name, "ordinary column",
                              "hidden or generated column"});
        const bool known = std::ranges::contains(columns, field.name, &column_metadata::name);
        if (!known && (mode == validation_mode::exact || (field.required && !field.has_default) || field.pk))
            issues.push_back({issue::unexpected_column, field.name, "absent", field.declared});
    }
}

void compare_indexes(schema_report& report, std::span<const column_metadata> columns,
                     const std::vector<sql::index_column>& indexes, validation_mode mode)
{
    auto& issues = report.issues;
    for (const auto& index : indexes) {
        if (index.pk)
            continue;
        if (!std::ranges::contains(columns, index.column_name, &column_metadata::name)
            && (index.unique_key || mode == validation_mode::exact))
            issues.push_back({issue::unexpected_index, index.column_name, "absent", index.name});
    }

    for (const auto& field : columns) {
        int unique_count = 0;
        int index_count = 0;
        for (const auto& index : indexes) {
            if (index.pk || index.column_name != field.name)
                continue;
            if (index.unique_key)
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
            return field.constraint() != nullptr;
        })))
        report.issues.push_back({issue::enforcement_disabled, "", "foreign_keys ON", "OFF"});

    for (const auto& field : columns) {
        if (!field.constraint())
            continue;
        const auto& fk = *field.reference;
        const auto expected = describe_reference(fk.table, fk.column, detail::action_sql(fk.on_delete),
                                                 detail::action_sql(fk.on_update));
        const auto found = std::ranges::find(actual, field.name, &foreign_info::column_name);
        if (found == actual.end()) {
            report.issues.push_back({issue::foreign_key_mismatch, std::string(field.name),
                                     expected, "missing"});
            continue;
        }
        if (found->parent != fk.table || found->target != fk.column
            || found->on_delete != detail::action_sql(fk.on_delete)
            || found->on_update != detail::action_sql(fk.on_update))
            report.issues.push_back({issue::foreign_key_mismatch, found->column_name, expected,
                describe_reference(found->parent, found->target.value_or(""),
                                   found->on_delete, found->on_update)});
    }

    for (const auto& fk : actual) {
        const auto field = std::ranges::find(columns, fk.column_name, &column_metadata::name);
        if (fk.width != 1 || std::ranges::count(actual, fk.column_name, &foreign_info::column_name) > 1)
            report.issues.push_back({issue::unsupported_definition, fk.column_name,
                                     "one single-column reference", "composite or multiple references"});
        if (field == columns.end() || !field->constraint())
            report.issues.push_back({issue::foreign_key_mismatch, fk.column_name, "absent",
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
        SELECT type, wr, strict, (SELECT foreign_keys FROM pragma_foreign_keys) AS enforced,
               (SELECT ignore_check_constraints FROM pragma_ignore_check_constraints) AS ignored_checks
        FROM pragma_table_list WHERE schema = 'main' AND name = ? COLLATE NOCASE
    )", table);
    if (!tables)
        return refql::unexpected(std::move(tables.error()));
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
        return refql::unexpected(std::move(fields.error()));
    compare_columns(report, definition, types, *fields, mode);
    if (!definition.expressions.empty() || std::ranges::any_of(*fields, [](auto& f) { return f.has_default || f.hidden >= 2; })) {
        if (auto valid = detail::column_expressions.validate(db, definition, mode, report); !valid)
            return unexpected(std::move(valid.error()));
    }

    if (info.ignored_checks && (!definition.checks.empty() || std::ranges::any_of(definition.columns,
            [](auto& c) { return c.document != document_storage::none; })))
        report.issues.push_back({issue::enforcement_disabled, "", "CHECK", "ignore_check_constraints"});
    auto indexes = sql::compare_objects(db, detail::column_expressions, definition, mode, report, false);
    if (!indexes)
        return refql::unexpected(std::move(indexes.error()));
    auto singles = sql::compare_indexes(report, definition, mode, *indexes);
    compare_indexes(report, columns, singles, mode);
    // INTEGER PRIMARY KEY DESC has a separate index and cannot generate rowids.
    if (std::ranges::any_of(*indexes, &sql::index_column::pk)) {
        for (const auto& column : columns)
            if (column.generated)
                report.issues.push_back({issue::primary_key_mismatch, std::string(column.name),
                                         "rowid alias", "separate primary key index"});
    }

    auto references = inspect<foreign_info>(db, R"(
        SELECT id, "from" AS column_name, "table" AS parent, "to" AS target,
               on_delete, on_update, count(*) OVER (PARTITION BY id) AS width
        FROM pragma_foreign_key_list(?, 'main') ORDER BY id, seq
    )", table);
    if (!references)
        return refql::unexpected(std::move(references.error()));
    if (!info.enforced && std::ranges::any_of(definition.relationships, [](auto fk) { return !fk.logical; }))
        report.issues.push_back({issue::enforcement_disabled, "", "foreign_keys ON", "OFF"});
    sql::compare_relationships(report, definition, *references);
    compare_references(report, columns, *references, info.enforced);
    return report;
}

} // namespace refql::sqlite
