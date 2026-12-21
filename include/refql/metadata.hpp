#pragma once

#include <optional>
#include <span>
#include <string_view>

namespace refql {

enum class referential_action
{
    none,
    restrict,
    cascade,
    set_null,
    set_default,
};

// Runtime descriptors retain names and policies, never reflection objects.
struct reference_metadata
{
    std::string_view table;
    std::string_view column;
    referential_action on_delete;
    referential_action on_update;
};

struct column_metadata
{
    std::string_view name;
    bool nullable;
    bool primary_key;
    bool generated;
    bool unique;
    bool indexed;
    std::optional<reference_metadata> reference;
    bool integer = false; // Built-in integer member, excluding bool and custom codecs.
};

struct index_metadata
{
    std::span<const std::size_t> columns; // Ordered persisted column positions.
};

struct table_metadata
{
    std::string_view name;
    std::span<const column_metadata> columns;
    std::size_t key_index; // columns.size() for a keyless table
    std::span<const index_metadata> composite_indexes{};
};

} // namespace refql
