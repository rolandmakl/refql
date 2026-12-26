#ifndef REFQL_RECORD_SOURCE_H
#define REFQL_RECORD_SOURCE_H

#include <cstdint>
#include <memory>

namespace refql::detail {

// Compare ownership, not addresses. Releasing a result and allocating another
// at the same address must invalidate the previous column layout.
class record_source
{
    std::weak_ptr<const void> owner_;
    std::uint64_t execution_ = 0;

public:
    bool changed(const auto& owner, std::uint64_t execution = 0)
    {
        if (execution_ == execution && !owner_.owner_before(owner) && !owner.owner_before(owner_))
            return false;
        owner_ = owner;
        execution_ = execution;
        return true;
    }
};

} // namespace refql::detail

#endif // REFQL_RECORD_SOURCE_H
