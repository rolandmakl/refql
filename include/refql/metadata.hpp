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

enum class document_storage : unsigned char { none, text, binary };
enum class column_write { ordinary, defaulted, identity, generated };
enum class generation_storage { stored, virtual_ };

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

    column_write write = column_write::ordinary;
    document_storage document = document_storage::none;

    constexpr bool insertable() const noexcept
    {
        return !generated && write != column_write::identity && write != column_write::generated;
    }
    constexpr bool updatable() const noexcept { return !primary_key && insertable(); }
    constexpr bool required() const noexcept { return insertable() && !nullable && write != column_write::defaulted; }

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

struct key_metadata
{
    std::span<const std::size_t> columns;
};

struct relationship_metadata
{
    std::span<const std::size_t> columns;
    std::string_view table;
    std::span<const char* const> targets;
    referential_action on_delete;
    referential_action on_update;
    bool logical;
};

struct table_metadata
{
    std::string_view name;
    std::span<const column_metadata> columns;
    std::size_t key_index; // columns.size() for a keyless table
    std::span<const index_metadata> composite_indexes{};
    std::span<const std::size_t> key_columns{};
    std::span<const key_metadata> unique_keys{};
    std::span<const relationship_metadata> relationships{};

    constexpr std::size_t insert_width() const noexcept
    {
        std::size_t count = 0;
        for (auto& column : columns) count += column.insertable();
        return count;
    }

    // The key parameters follow the assignments.
    constexpr std::size_t update_width() const noexcept
    {
        std::size_t count = 0;
        for (auto& column : columns) count += column.primary_key || column.updatable();
        return count;
    }

    constexpr std::span<const std::size_t> conflict_group(std::span<const std::size_t> fields) const
    {
        if (fields.size() < 2)
            return {};
        auto matches = [&](auto group) {
            if (group.size() != fields.size()) return false;
            for (std::size_t i = 0; i < fields.size(); ++i)
                if (group[i] != fields[i]) return false;
            return true;
        };
        if (matches(key_columns)) return key_columns;
        for (auto group : unique_keys)
            if (matches(group.columns)) return group.columns;
        return {};
    }

    // Older manually constructed descriptors specify only key_index.
    constexpr auto key() const noexcept
    {
        if (!key_columns.empty()) return key_columns;
        return std::span<const std::size_t>{&key_index, key_index < columns.size() ? 1u : 0u};
    }
};

} // namespace refql

#endif // REFQL_METADATA_H
