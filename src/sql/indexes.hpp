#pragma once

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
};

// Compare complete ordered lists. Return only simple indexes to the
// existing uniqueness, primary key and per-column checks.
inline std::vector<index_column> compare_indexes(schema_report& report, table_metadata table,
                                                 validation_mode mode, std::span<const index_column> rows)
{
    using issue = schema_issue_kind;
    std::vector<index_column> singles;
    std::vector<bool> matched(table.composite_indexes.size());
    auto groups = rows | std::views::chunk_by([](const auto& a, const auto& b) { return a.name == b.name; });
    for (auto group : groups) {
        const auto& first = group.front();
        if (!std::ranges::all_of(group, &index_column::supported)
            || (group.size() > 1 && (first.pk || first.unique_key))) {
            report.issues.push_back({issue::unsupported_definition, first.column_name,
                                     "simple constraint or ascending column index", first.name});
            continue;
        }
        if (group.size() == 1) {
            singles.push_back(first);
            continue;
        }
        bool found = false;
        for (std::size_t i = 0; i < matched.size(); ++i) {
            if (!matched[i] && std::ranges::equal(group, table.composite_indexes[i].columns,
                    std::ranges::equal_to{}, &index_column::column_name,
                    [&](std::size_t pos) { return table.columns[pos].name; })) {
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
            report.issues.push_back({issue::missing_index, "", index_columns(table, table.composite_indexes[i]),
                                     "absent"});
    return singles;
}

} // namespace refql::sql
