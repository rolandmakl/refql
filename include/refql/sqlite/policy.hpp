#pragma once

#include <refql/policy.hpp>

namespace refql::sqlite {

using refql::operator|;

struct key_retrieval {};

/// Read each generated INTEGER PRIMARY KEY from the connection in an explicit transaction.
struct rowid_keys
{
    using policy_category = key_retrieval;
};

} // namespace refql::sqlite
