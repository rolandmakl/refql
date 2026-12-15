#include "range.hpp"

namespace numbers {

refql::result<void> bind_value(writer& out, int index, std::int64_t value)
{
    if (index != static_cast<int>(out.values.size()) + 1)
        return std::unexpected(refql::error{1, 1, "wrong parameter order", "bind"});
    out.values.push_back(value);
    return {};
}

refql::result<void> execute_select(connection& db, refql::select_request<writer, reader> request)
{
    using enum refql::expression_op;
    const auto& query = request.query;
    const auto p = query.predicate;
    if (request.table.columns.size() != 1 || request.table.columns[0].name != "number"
        || p.size() != 3 || p[0].operation != greater_equal || p[1].operation != less
        || p[2].operation != logical_and || p[0].field_index != 0 || p[1].field_index != 0
        || p[0].operand_index != 1 || p[1].operand_index != 2 || !query.has_limit
        || query.has_offset || !query.ordering.empty())
        return std::unexpected(refql::error{1, 1, "unsupported shape", "select"});

    db.projected = !query.projection.empty();
    if (db.projected && (query.projection.size() != 1 || query.projection[0].field_index != 0))
        return std::unexpected(refql::error{1, 1, "unsupported projection", "select"});

    writer out;
    if (auto result = request.write(out); !result)
        return result;
    auto remaining = out.values.at(2);
    for (auto number : db.data) {
        if (!remaining)
            break;
        if (number >= out.values.at(0) && number < out.values.at(1)) {
            if (auto result = request.read({number}); !result)
                return result;
            --remaining;
        }
    }
    return {};
}

} // namespace numbers
