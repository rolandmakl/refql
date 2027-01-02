#ifndef REFQL_SQL_AST_RESOLUTION_H
#define REFQL_SQL_AST_RESOLUTION_H

#include <refql/sql/ast/inspection.hpp>

namespace refql::sql::ast {

enum class type_kind
{
    unknown, null, boolean, smallint, integer, bigint, real, double_precision, numeric,
    text, blob, date, time, timestamp, timestamptz, json, jsonb
};

struct type
{
    type_kind kind = type_kind::unknown;
    bool nullable = true;
    constexpr bool operator==(const type&) const = default;
};

enum class semantic_error_kind
{
    unknown_column, ambiguous_column, incompatible_types, unsupported_operator,
    unsupported_function, invalid_cast, invalid_argument_count, forbidden_parameter,
    forbidden_subquery, forbidden_aggregate, forbidden_window_function,
    foreign_table_reference, non_deterministic_expression, circular_dependency,
    unsupported_backend_feature
};

struct semantic_error
{
    semantic_error_kind kind;
    source_range source;
    std::string message;
};

struct resolution_options
{
    ast::context context = context::standalone;
    std::string_view target{}; // Persisted name of a generated column, when known.
};

namespace detail {

struct resolved_node
{
    ast::type type;
    std::string symbol; // Canonical column, function, cast or literal spelling.
    bool identity_cast = false;
};

class resolver;

} // namespace detail

/// Owns the syntax, resolved names and types. Column indices refer to the
/// supplied descriptor, which need not outlive this result.
class resolved_tree
{
    ast::tree tree_;
    std::vector<detail::resolved_node> nodes_;
    std::vector<std::size_t> dependencies_;
    std::string backend_;
    ast::context context_;
    bool complete_ = true;

    friend class detail::resolver;
    resolved_tree(tree_view source, std::string_view backend, ast::context use)
        : tree_(source), backend_(backend), context_(use) { nodes_.reserve(source.size()); }

public:
    [[nodiscard]] const ast::tree& tree() const noexcept { return tree_; }
    [[nodiscard]] ast::type type(id index) const { return nodes_.at(index.value).type; }
    [[nodiscard]] std::string_view symbol(id index) const { return nodes_.at(index.value).symbol; }
    [[nodiscard]] bool identity_cast(id index) const { return nodes_.at(index.value).identity_cast; }
    [[nodiscard]] std::span<const std::size_t> dependencies() const noexcept { return dependencies_; }
    [[nodiscard]] std::string_view backend() const noexcept { return backend_; }
    [[nodiscard]] ast::context context() const noexcept { return context_; }
    [[nodiscard]] bool complete() const noexcept { return complete_; }
};

using resolution_result = refql::expected<resolved_tree, semantic_error>;

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_RESOLUTION_H
