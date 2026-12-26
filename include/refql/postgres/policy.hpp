#ifndef REFQL_POSTGRES_POLICY_H
#define REFQL_POSTGRES_POLICY_H

#include <refql/policy.hpp>

#include <chrono>
#include <cstddef>

namespace refql::postgres {

using refql::operator|;

struct execution_strategy {};

/// Maximum result rows buffered together by libpq for a streaming SELECT.
struct chunked
{
    using policy_category = execution_strategy;
    std::size_t rows = 64;
};

/// Opt into a bounded active wait between chunks before blocking in libpq.
struct active_wait
{
    using policy_category = active_wait;
    std::chrono::microseconds budget{12};
};

/// Look up each key with a correlated LEFT JOIN LATERAL in the grouped statement.
struct lateral_lookup
{
    using policy_category = execution_strategy;
};

/// Restrict multi-row UPDATE targets to the integer keys already bound in VALUES.
struct key_prefilter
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

#endif // REFQL_POSTGRES_POLICY_H
