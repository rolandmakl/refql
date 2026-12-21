#pragma once

#include <refql/policy.hpp>

#include <cstddef>

namespace refql::postgres {

using refql::operator|;

struct execution_strategy {};

/// Look up each key with a correlated LEFT JOIN LATERAL in the grouped statement.
struct lateral_lookup
{
    using policy_category = execution_strategy;
};

/// Use binary COPY FROM STDIN with refql::without_keys in a caller-owned transaction.
struct binary_copy
{
    using policy_category = execution_strategy;
};

/// Maximum generated-key inserts submitted together. Execution requires an explicit transaction.
struct pipelined
{
    using policy_category = execution_strategy;
    std::size_t window = 64;
};

} // namespace refql::postgres
