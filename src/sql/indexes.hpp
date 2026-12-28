#ifndef REFQL_SQL_INDEXES_H
#define REFQL_SQL_INDEXES_H

#include <ranges>
#include <refql/schema.hpp>
#include "identifier.hpp"

namespace refql::sql {

// Both catalog queries deliver one row per key column in index order.
// Physical names group the rows but do not participate in schema identity.
struct index_column
{
    std::string name;
    std::string column_name;
    bool pk;
    bool unique_key;
    bool supported;
    bool descending;
    bool nulls_first;
};

// Compare complete ordered lists. Return only simple indexes to the
// existing uniqueness, primary key and per-column checks.
inline std::vector<index_column> compare_indexes(schema_report& report, table_metadata table,
                                                 validation_mode mode, std::span<const index_column> rows,
                                                 bool explicit_nulls = false)
{
    using issue = schema_issue_kind;
    std::vector<index_column> singles;
    std::vector<bool> matched(table.composite_indexes.size());
    bool primary = false;
    std::vector<bool> unique(table.unique_keys.size());
    auto groups = rows | std::views::chunk_by([](const auto& a, const auto& b) { return a.name == b.name; });
    for (auto group : groups) {
        const auto& first = group.front();
        if (!std::ranges::all_of(group, &index_column::supported)
            || (group.size() == 1 && (first.descending || (explicit_nulls && first.nulls_first)))
            || ((first.pk || first.unique_key) && std::ranges::any_of(group, [&](const auto& c) {
                    return c.descending || (explicit_nulls && c.nulls_first);
                }))) {
            report.issues.push_back({issue::unsupported_definition, first.column_name,
                                     "simple constraint or column index", first.name});
            continue;
        }
        if (group.size() == 1) {
            singles.push_back(first);
            continue;
        }
        if (first.pk || first.unique_key) {
            auto matches = [&](auto indices) {
                return std::ranges::equal(group, indices, {}, &index_column::column_name,
                    [&](auto i) { return table.columns[i].name; });
            };
            if (first.pk && matches(table.key())) {
                primary = true;
                continue;
            }
            auto key = std::ranges::find_if(table.unique_keys, matches, &key_metadata::columns);
            if (first.pk || key == table.unique_keys.end() || unique[key - table.unique_keys.begin()])
                report.issues.push_back({issue::unsupported_definition, first.column_name,
                                         "declared primary or unique key", first.name});
            else
                unique[key - table.unique_keys.begin()] = true;
            continue;
        }
        bool found = false;
        for (std::size_t i = 0; i < matched.size(); ++i) {
            auto index = table.composite_indexes[i];
            if (matched[i] || group.size() != index.columns.size())
                continue;
            auto matches = [&](std::size_t j) {
                auto& column = table.columns[index.columns[j]];
                return group[j].column_name == column.name
                    && group[j].descending == (index.order(j) == index_order::descending)
                    && (!explicit_nulls || !column.nullable
                        || group[j].nulls_first == (index.order(j) == index_order::ascending));
            };
            if (std::ranges::all_of(std::views::iota(std::size_t{}, group.size()), matches)) {
                matched[i] = true;
                found = true;
                break;
            }
        }
        if (!found && mode == validation_mode::exact)
            report.issues.push_back({issue::unexpected_index, first.column_name, "absent", first.name});
    }
    for (std::size_t i = 0; i < matched.size(); ++i)
        if (!matched[i])
            report.issues.push_back({issue::missing_index, "",
                                     index_columns(table, table.composite_indexes[i], explicit_nulls), "absent"});
    if (table.key().size() > 1 && !primary)
        report.issues.push_back({issue::primary_key_mismatch, "", index_columns(table, {table.key()}), "absent"});
    for (std::size_t i = 0; i < unique.size(); ++i)
        if (!unique[i])
            report.issues.push_back({issue::unique_mismatch, "",
                                     index_columns(table, {table.unique_keys[i].columns}), "absent"});
    return singles;
}

// Both catalogs order rows by constraint and component position.
// Consume composite references before the existing scalar comparisons.
inline void compare_relationships(schema_report& report, table_metadata table, auto& rows)
{
    using issue = schema_issue_kind;
    std::vector<bool> matched(table.relationships.size());
    for (auto group : rows | std::views::chunk_by([](const auto& a, const auto& b) { return a.id == b.id; })) {
        if (group.size() == 1)
            continue;
        const auto& first = group.front();
        auto matches = [&](relationship_metadata fk) {
            if (fk.logical || fk.columns.size() != group.size() || fk.table != first.parent
                || action_sql(fk.on_delete) != first.on_delete || action_sql(fk.on_update) != first.on_update)
                return false;
            for (std::size_t i = 0; i < group.size(); ++i)
                if (table.columns[fk.columns[i]].name != group[i].column_name || group[i].target != fk.targets[i])
                    return false;
            return true;
        };
        auto it = std::ranges::find_if(table.relationships, matches);
        if (it == table.relationships.end() || matched[it - table.relationships.begin()])
            report.issues.push_back({issue::foreign_key_mismatch, first.column_name,
                                     "declared composite reference", first.parent});
        else
            matched[it - table.relationships.begin()] = true;
    }
    for (std::size_t i = 0; i < matched.size(); ++i) {
        auto fk = table.relationships[i];
        if (!matched[i] && !fk.logical)
            report.issues.push_back({issue::foreign_key_mismatch, index_columns(table, {fk.columns}),
                                     std::string(fk.table), "absent"});
    }
    std::erase_if(rows, [](const auto& row) { return row.width > 1; });
}

} // namespace refql::sql

#endif // REFQL_SQL_INDEXES_H
