#pragma once

#include <refql/policy.hpp>

#include <cstddef>

namespace refql::postgres {

using refql::operator|;

struct execution_strategy {};

/// Maximum generated-key inserts submitted together. Execution requires an explicit transaction.
struct pipelined
{
    using policy_category = execution_strategy;
    std::size_t window = 64;
};

} // namespace refql::postgres
