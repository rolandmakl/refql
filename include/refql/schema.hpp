#ifndef REFQL_SCHEMA_H
#define REFQL_SCHEMA_H

#include <algorithm>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <refql/error.hpp>
#include <refql/reflection/entity.hpp>

namespace refql {

enum class validation_mode
{
    exact,
    compatible,
};

enum class schema_issue_kind
{
    missing_table,
    missing_column,
    unexpected_column,
    type_mismatch,
    nullability_mismatch,
    primary_key_mismatch,
    unique_mismatch,
    missing_index,
    unexpected_index,
    foreign_key_mismatch,
    enforcement_disabled,
    unsupported_definition,
};

struct schema_issue
{
    schema_issue_kind kind;
    std::string column;
    std::string expected;
    std::string actual;
};

struct schema_report
{
    std::string table;
    std::vector<schema_issue> issues;

    [[nodiscard]] bool valid() const noexcept { return issues.empty(); }
};

struct schema_validation_report
{
    std::vector<schema_report> tables;

    [[nodiscard]] bool valid() const noexcept
    {
        return std::ranges::all_of(tables, &schema_report::valid);
    }
};

// The backend supplies physical type information alongside the shared metadata.
/// Execute table and index creation. Start an explicit transaction for atomic multi-statement creation.
template<reflected_record T, class DB>
[[nodiscard]] result<void> create_table(DB& db)
{
    return execute_create_table(db, describe_table(db, std::type_identity<T>{}));
}

/// Inspect the live schema. Drift is reported as issues in a successful result.
template<reflected_record T, class DB>
[[nodiscard]] result<schema_report> validate_table(DB& db, validation_mode mode = validation_mode::exact)
{
    return execute_validate_table(db, describe_table(db, std::type_identity<T>{}), mode);
}

// Inspect exactly the requested tables in order. Drift is a finding, so
// continue collecting reports. An inspection error stops the operation.
/// Check the requested tables in order. An inspection error stops the operation.
template<reflected_record... Entities, class DB>
    requires (sizeof...(Entities) > 0)
[[nodiscard]] result<schema_validation_report> validate_schema(DB& db, validation_mode mode = validation_mode::exact)
{
    schema_validation_report report;
    report.tables.reserve(sizeof...(Entities));
    result<void> status;
    auto inspect = [&]<class T>() {
        if (!status)
            return;
        auto table = validate_table<T>(db, mode);
        if (!table)
            status = std::unexpected(std::move(table.error()));
        else
            report.tables.push_back(std::move(*table));
    };
    (inspect.template operator()<Entities>(), ...);
    if (!status)
        return std::unexpected(std::move(status.error()));
    return report;
}

} // namespace refql

#endif // REFQL_SCHEMA_H
