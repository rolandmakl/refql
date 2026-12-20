#include <refql/postgres/policy.hpp>

using refql::postgres::pipelined;

struct alternate
{
    using policy_category = refql::postgres::execution_strategy;
};

void duplicate_setting()
{
    (void)(pipelined{32} | pipelined{64});
}

void conflicting_strategies()
{
    (void)(pipelined{} | alternate{});
}

void invalid_set()
{
    (void)refql::policy_set{pipelined{}, alternate{}};
}
