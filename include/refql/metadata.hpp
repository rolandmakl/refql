#ifndef REFQL_METADATA_H
#define REFQL_METADATA_H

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
    bool logical = false;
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

    constexpr const reference_metadata* constraint() const noexcept
    {
        return reference && !reference->logical ? &*reference : nullptr;
    }
};

enum class index_order { native, ascending, descending };

struct index_metadata
{
    std::span<const std::size_t> columns; // Ordered persisted column positions.
    std::span<const index_order> orders{};

    constexpr index_order order(std::size_t i) const
    {
        return orders.empty() ? index_order::native : orders[i];
    }
};

struct table_metadata
{
    std::string_view name;
    std::span<const column_metadata> columns;
    std::size_t key_index; // columns.size() for a keyless table
    std::span<const index_metadata> composite_indexes{};
};

} // namespace refql

#endif // REFQL_METADATA_H
