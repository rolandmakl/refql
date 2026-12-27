#include "runtime_bridge.hpp"

static_assert(__cplusplus > 202002L);

int main()
{
    auto visit = [](int& value) -> refql::result<void> {
        if (value < 0)
            return refql::unexpected(refql::error{1, 2, "negative", "visit", "22003", value});
        ++value;
        return {};
    };
    auto success = visit_value(41, visit);
    if (!success || !*success || **success != 42)
        return 1;

    auto failure = visit_value(-7, visit);
    if (failure || failure.error().sqlstate != "22003")
        return 2;
    const auto* detail = std::any_cast<int>(&failure.error().details);
    return detail && *detail == -7 ? 0 : 3;
}
