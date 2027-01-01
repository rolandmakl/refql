#ifndef REFQL_SQLITE_DECIMAL_H
#define REFQL_SQLITE_DECIMAL_H

#include <memory>
#include <refql/decimal.hpp>
#include <sqlite3.h>

namespace refql::sqlite::detail {

inline void decimal_output(sqlite3_context* context, refql::detail::decimal_result r) noexcept
{
    if (r.failure) sqlite3_result_error(context, r.failure, -1);
    else sqlite3_result_int64(context, r.value);
}

inline void decimal_value(sqlite3_context* context, int argc, sqlite3_value** args) noexcept
{
    using namespace refql::detail;
    if (argc != 6 && argc != 7) return sqlite3_result_error(context, "invalid decimal arity", -1);
    for (int i = 0; i < argc; ++i) {
        auto type = sqlite3_value_type(args[i]);
        if (i >= 5 && type == SQLITE_NULL) return sqlite3_result_null(context);
        if (type != SQLITE_INTEGER) return sqlite3_result_error(context, "expected integer coefficient", -1);
    }
    auto get = [&](int i) { return sqlite3_value_int64(args[i]); };
    for (int i = 1; i <= 3; ++i)
        if (get(i) < 0 || get(i) > 18) return sqlite3_result_error(context, "invalid decimal scale", -1);
    if (get(0) < 0 || get(0) > int(decimal_op::rescale) || (argc == 6) != (get(0) == int(decimal_op::rescale))
        || get(4) < 0 || get(4) > int(rounding::half_even))
        return sqlite3_result_error(context, "invalid decimal operation", -1);
    decimal_output(context, decimal_eval(decimal_op(get(0)), get(5), get(1), argc == 6 ? 1 : get(6),
                                         get(2), get(3), rounding(get(4))));
}

struct decimal_state
{
    refql::detail::decimal_total total;
    std::uint64_t count{};
    int shift{};
    rounding mode{};
    bool average{};
};

// sqlite3_aggregate_context returns zero-filled storage on its first call.
// A non-allocating lookup distinguishes an existing C++ object.
template<bool Remove>
void decimal_step(sqlite3_context* context, int argc, sqlite3_value** args) noexcept
{
    using namespace refql::detail;
    if (sqlite3_value_type(args[0]) == SQLITE_NULL) return;
    if (sqlite3_value_type(args[0]) != SQLITE_INTEGER)
        return sqlite3_result_error(context, "expected integer coefficient", -1);
    auto* state = static_cast<decimal_state*>(sqlite3_aggregate_context(context, 0));
    if (!state) {
        auto* memory = sqlite3_aggregate_context(context, sizeof(decimal_state));
        if (!memory) return sqlite3_result_error_nomem(context);
        state = std::construct_at(static_cast<decimal_state*>(memory));
        if (argc == 3) {
            auto shift = sqlite3_value_int64(args[1]), mode = sqlite3_value_int64(args[2]);
            if (shift < -18 || shift > 18 || mode < 0 || mode > int(rounding::half_even))
                return sqlite3_result_error(context, "invalid decimal average", -1);
            state->average = true;
            state->shift = int(shift);
            state->mode = rounding(mode);
        }
    }
    auto n = sqlite3_value_int64(args[0]);
    state->total.add(decimal_magnitude{magnitude(n)}, (n < 0) != Remove);
    if constexpr (Remove) --state->count;
    else ++state->count;
}

inline void decimal_final(sqlite3_context* context) noexcept
{
    using namespace refql::detail;
    auto* state = static_cast<decimal_state*>(sqlite3_aggregate_context(context, 0));
    if (!state || !state->count) return sqlite3_result_null(context);
    auto total = state->total;
    auto d = decimal_magnitude{state->average ? state->count : 1};
    if (state->shift > 0) total.amount = total.amount.scaled(state->shift);
    if (state->shift < 0) d = d.scaled(-state->shift);
    decimal_output(context, decimal_ratio(total, d, state->mode));
}

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_DECIMAL_H
