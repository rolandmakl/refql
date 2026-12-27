#include <refql/postgres/policy.hpp>

using refql::postgres::pipelined;

struct alternate
{
    using policy_category = refql::postgres::execution_strategy;
};

// Label each diagnostic even on compilers that omit the enclosing function.
#line 1 "duplicate_setting()"
void duplicate_setting()
{
    (void)(pipelined{32} | pipelined{64});
}

#line 1 "conflicting_strategies()"
void conflicting_strategies()
{
    (void)(pipelined{} | alternate{});
}

#line 1 "invalid_set()"
void invalid_set()
{
    (void)refql::policy_set{pipelined{}, alternate{}};
}
