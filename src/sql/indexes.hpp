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
    auto groups = rows | std::views::chunk_by([](const auto& a, const auto& b) { return a.name == b.name; });
    for (auto group : groups) {
        const auto& first = group.front();
        if (!std::ranges::all_of(group, &index_column::supported)
            || (group.size() == 1 && (first.descending || (explicit_nulls && first.nulls_first)))
            || (group.size() > 1 && (first.pk || first.unique_key))) {
            report.issues.push_back({issue::unsupported_definition, first.column_name,
                                     "simple constraint or column index", first.name});
            continue;
        }
        if (group.size() == 1) {
            singles.push_back(first);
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
    return singles;
}

} // namespace refql::sql

#endif // REFQL_SQL_INDEXES_H
