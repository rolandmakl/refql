#pragma once

#include <string>
#include <type_traits>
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

// The backend supplies physical type information alongside the shared metadata.
template<reflected_record T, class DB>
[[nodiscard]] result<void> create_table(DB& db)
{
    return execute_create_table(db, describe_table(db, std::type_identity<T>{}));
}

template<reflected_record T, class DB>
[[nodiscard]] result<schema_report> validate_table(DB& db,
                                                    validation_mode mode = validation_mode::exact)
{
    return execute_validate_table(db, describe_table(db, std::type_identity<T>{}), mode);
}

} // namespace refql
