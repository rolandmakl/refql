#include "runtime_bridge.hpp"

#if __cplusplus != 202002L || defined(__cpp_impl_reflection)
#error "The runtime side must compile in plain C++20"
#endif

refql::result<std::unique_ptr<int>> visit_value(int value, refql::operation_callback<int> visit)
{
    auto status = visit(value);
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return std::make_unique<int>(value);
}
