#ifndef REFQL_SQL_INSPECTION_H
#define REFQL_SQL_INSPECTION_H

#include <refql/schema.hpp>
#include <refql/metadata.hpp>

namespace refql::sql {

struct relation_name { std::string name; };
struct relation_type { bool is_view; };

inline auto names(std::vector<relation_name> rows)
{
    std::vector<std::string> result;
    result.reserve(rows.size());
    for (auto& row : rows)
        result.push_back(std::move(row.name));
    return result;
}

inline std::optional<relation_kind> kind(const std::vector<relation_type>& rows)
{
    if (rows.empty())
        return {};
    return rows.front().is_view ? relation_kind::view : relation_kind::table;
}

struct index_row
{
    std::string name;
    bool unique_key;
    bool pk;
    bool partial;
    std::optional<std::string> column_name;
    std::optional<bool> descending;
    std::optional<bool> nulls_first;
    bool supported;
    std::optional<std::string> expression;
    std::optional<std::string> predicate;
};

// Both catalog queries order by index name and key position.
inline auto indexes(std::vector<index_row> rows, auto parse)
{
    std::vector<inspected_index> result;
    for (auto& row : rows) {
        if (result.empty() || result.back().name != row.name)
            result.push_back({std::move(row.name), row.unique_key, row.pk, row.partial, {}});
        result.back().supported &= row.supported;
        auto order = row.descending.transform([](bool desc) {
            return desc ? index_order::descending : index_order::ascending;
        });
        result.back().terms.push_back({std::move(row.column_name), order, row.nulls_first});
        if (row.expression) result.back().terms.back().expression = parse(*row.expression);
        if (row.predicate && !result.back().predicate) result.back().predicate = parse(*row.predicate);
    }
    return result;
}

struct reference_row
{
    std::optional<std::string> name;
    int position;
    std::string field;
    std::string parent;
    std::optional<std::string> target;
    std::string on_delete;
    std::string on_update;
};

inline referential_action action(std::string_view text)
{
    using enum referential_action;
    if (text == "r" || text == "RESTRICT") return restrict;
    if (text == "c" || text == "CASCADE") return cascade;
    if (text == "n" || text == "SET NULL") return set_null;
    if (text == "d" || text == "SET DEFAULT") return set_default;
    return none;
}

inline result<std::vector<inspected_foreign_key>> foreign_keys(std::vector<reference_row> rows)
{
    std::vector<inspected_foreign_key> result;
    for (auto& row : rows) {
        if (row.position == 1)
            result.push_back({std::move(row.name), std::move(row.parent), {}, {},
                              action(row.on_delete), action(row.on_update)});
        if (result.empty() || !std::cmp_equal(row.position, result.back().columns.size() + 1))
            return refql::unexpected(error{-1, -1, "invalid foreign key positions", "inspect_foreign_keys"});
        result.back().columns.push_back(std::move(row.field));
        result.back().target_columns.push_back(std::move(row.target));
    }
    return result;
}

// Views expose columns by name. A SELECT expression can lack type and
// nullability metadata, particularly in SQLite. Unknowns stay unchecked.
template<class Column>
schema_report compare_view(const auto& view, validation_mode mode,
                           const std::vector<Column>& fields,
                           auto expected_type, auto compatible)
{
    using issue = schema_issue_kind;
    schema_report report{std::string(view.name), {}};
    for (std::size_t i = 0; i < view.columns.size(); ++i) {
        const auto& column = view.columns[i];
        const auto found = std::ranges::find(fields, column.name, &Column::name);
        const auto type = expected_type(view.types[i]);
        if (found == fields.end()) {
            report.issues.push_back({issue::missing_column, std::string(column.name),
                                     std::string(type), "missing"});
            continue;
        }
        if (found->declared_type && !compatible(view.types[i], *found))
            report.issues.push_back({issue::type_mismatch, found->name, std::string(type), *found->declared_type});
        if (found->nullable && column.nullable != *found->nullable)
            report.issues.push_back({issue::nullability_mismatch, found->name,
                column.nullable ? "nullable" : "NOT NULL", *found->nullable ? "nullable" : "NOT NULL"});
    }
    if (mode == validation_mode::exact) {
        for (const auto& field : fields)
            if (!std::ranges::contains(view.columns, field.name, &column_metadata::name))
                report.issues.push_back({issue::unexpected_column, field.name, "absent",
                                         field.declared_type.value_or("unknown type")});
    }
    return report;
}

} // namespace refql::sql

#endif // REFQL_SQL_INSPECTION_H
