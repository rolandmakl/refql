#ifndef REFQL_SQLITE_POLICY_H
#define REFQL_SQLITE_POLICY_H

#include <refql/policy.hpp>

namespace refql::sqlite {

using refql::operator|;

/// Read each generated INTEGER PRIMARY KEY from the connection in an explicit transaction.
struct rowid_keys
{
    using policy_category = refql::key_retrieval;
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_POLICY_H
