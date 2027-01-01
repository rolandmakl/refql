#include "range.hpp"

#include <algorithm>

namespace numbers {

refql::result<void> bind_value(writer& out, int index, std::int64_t value)
{
    if (index != static_cast<int>(out.values.size()) + 1)
        return refql::unexpected(refql::error{1, 1, "wrong parameter order", "bind"});
    out.values.push_back(value);
    return {};
}

// The C++20 driver gets coordinates and bindings independently of SQL.
refql::result<prepared_merge> prepare_insert_handle(connection&, refql::insert_description query)
{
    using namespace refql;
    if (query.table.name == "partial") {
        if (query.columns.size() != 1 || query.columns[0] != 1 ||
            query.table.columns[0].write != column_write::defaulted ||
            query.table.columns[2].insertable())
            return unexpected(error{1, 1, "wrong partial insert description", "prepare"});
        return prepared_merge{true};
    }
    auto change = query.on_conflict;
    using op = value_operation;
    constexpr auto domain = aggregate_input::i64;
    const sql::ast::scalar_tree sum{
        {op::field, domain, {0, 1}}, {op::field, domain, {1, 1}}, {op::add, domain}};
    if (query.conflict != 0 || !change || change->kind != crud_operation::update
        || change->assignments.size() != 1 || change->assignments[0] != 1
        || change->inputs.size() != 1 || change->inputs[0].operation != assignment_kind::expression
        || change->assignment_expressions.size() != 1 || change->assignment_expressions.front().scalar != sum
        || change->predicate.size() != 1 || change->predicate.front() != expression_node{
            expression_op::greater, {1, 1}, 1, 1})
        return refql::unexpected(error{1, 1, "wrong conflict description", "prepare"});
    return prepared_merge{};
}

refql::result<std::int64_t> execute_mutation(prepared_merge& plan, refql::mutation_request<writer> request)
{
    writer out;
    if (auto bound = request.write(out); !bound)
        return refql::unexpected(std::move(bound.error()));
    if (plan.partial) return std::int64_t(out.values == std::vector<std::int64_t>{7});
    if (out.values != std::vector<std::int64_t>{4, 8, 3})
        return refql::unexpected(refql::error{1, 1, "wrong conflict bindings", "bind"});
    return 1;
}

// Only support "set number = value where number > minimum" in this fixture.
refql::result<std::int64_t> execute_mutation(connection& db, refql::mutation_request<writer> request)
{
    auto& query = request.query;
    writer out;
    if (auto bound = request.write(out); !bound)
        return refql::unexpected(std::move(bound.error()));
    if (query.kind != refql::crud_operation::update || query.assignments.size() != 1
        || query.assignments[0] != 0 || query.all_rows || query.predicate.size() != 1
        || query.predicate[0] != refql::expression_node{refql::expression_op::greater, {0, 0}, 1, 1}
        || out.values.size() != 2)
        return refql::unexpected(refql::error{1, 1, "unsupported change", "update"});
    std::int64_t changed = 0;
    for (auto& number : db.data) {
        if (number > out.values[1]) {
            number = out.values[0];
            ++changed;
        }
    }
    return changed;
}

refql::result<void> execute_select(connection& db, refql::select_request<writer, reader> request)
{
    using enum refql::expression_op;
    const auto& query = request.query;
    // This backend only supports single-source ranges. Verify that even
    // unsupported joins arrive as C++20 metadata before declining the request.
    if (!query.joins.empty()) {
        const auto& edge = query.joins.front();
        if (query.sources.size() == 2 && query.joins.size() == 1
            && edge.kind == refql::join_kind::inner && edge.foreign_key == refql::column_ref{0, 0}
            && edge.target == refql::column_ref{1, 0}
            && query.sources[0].table.name == "link" && query.sources[1].table.name == "sample"
            && query.projection.size() == 1 && query.projection[0].column == edge.target)
            return refql::unexpected(refql::error{2, 2, "joins unsupported", "select"});
        return refql::unexpected(refql::error{1, 1, "unexpected join description", "select"});
    }
    if (!query.grouping.empty() || !query.having.empty()) {
        writer out;
        if (auto result = request.write(out); !result)
            return result;
        constexpr auto rows = refql::aggregate_kind::count_rows;
        if (query.grouping.size() == 1 && query.grouping.front() == refql::column_ref{0, 0}
            && query.projection.size() == 1 && query.projection.front() == refql::projection_term{{0, 0}}
            && query.having.size() == 1 && query.having.front().aggregate == rows
            && query.having.front().operation == greater_equal && query.having.front().operand_index == 3
            && query.ordering.size() == 1 && query.ordering.front().aggregate == rows
            && query.ordering.front().direction == refql::sort_direction::descending
            && query.has_limit && query.has_offset && out.values == std::vector<std::int64_t>{3, 7, 5, 2, 1})
            return refql::unexpected(refql::error{3, 3, "grouping unsupported", "select"});
        return refql::unexpected(refql::error{1, 1, "unexpected grouping description", "select"});
    }
    const auto p = query.predicate;
    if (!refql::sql::ast::valid_links(p) || refql::sql::ast::child(p, 0).size() != 1
        || refql::sql::ast::child(p, 1).size() != 1)
        return refql::unexpected(refql::error{1, 1, "invalid filter tree", "select"});
    if (query.sources.size() != 1 || query.sources.front().table.columns.size() != 1
        || query.sources.front().table.columns[0].name != "number"
        || p.size() != 3 || p[0].operation != greater_equal || p[1].operation != less
        || p[2].operation != logical_and || p[0].column != refql::column_ref{0, 0}
        || p[1].column != refql::column_ref{0, 0}
        || p[0].operand_index != 1 || p[1].operand_index != 2 || !query.has_limit
        || query.has_offset || !query.ordering.empty())
        return refql::unexpected(refql::error{1, 1, "unsupported shape", "select"});

    db.projected = !query.projection.empty();
    if (db.projected && (query.projection.size() != 1 || query.projection[0].column != refql::column_ref{0, 0}))
        return refql::unexpected(refql::error{1, 1, "unsupported projection", "select"});

    writer out;
    if (auto result = request.write(out); !result)
        return result;
    // A driver can inspect a computed projection without reflection or a
    // dependency on the SQL renderer. Check program and binding order here.
    if (!query.expressions.empty()) {
        using op = refql::value_operation;
        constexpr auto domain = refql::aggregate_input::i64;
        const refql::sql::ast::scalar_tree expected{
            {op::field, domain, {0, 0}}, {op::parameter, domain}, {op::add, domain},
            {op::parameter, domain}, {op::multiply, domain}};
        if (db.projected && query.projection[0].computed()
            && query.expressions.size() == 1 && std::ranges::equal(query.expressions.front().nodes, expected)
            && out.values == std::vector<std::int64_t>{1, 4, 3, 7, 2})
            return refql::unexpected(refql::error{4, 4, "expressions unsupported", "select"});
        return refql::unexpected(refql::error{1, 1, "unexpected expression description", "select"});
    }
    auto remaining = out.values.at(2);
    const auto kind = db.projected ? query.projection[0].aggregate : refql::aggregate_kind::none;
    if (kind == refql::aggregate_kind::count_rows || kind == refql::aggregate_kind::count) {
        if (!remaining)
            return {};
        std::int64_t count = 0;
        for (auto number : db.data)
            if (number >= out.values.at(0) && number < out.values.at(1))
                ++count;
        return request.read({count});
    }
    if (kind != refql::aggregate_kind::none)
        return refql::unexpected(refql::error{1, 1, "unsupported aggregate", "select"});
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

refql::result<prepared_range> prepare_select_handle(connection& db, refql::select_description query)
{
    if (!query.has_limit || query.predicate.size() != 3)
        return refql::unexpected(refql::error{1, 1, "unsupported range", "prepare"});
    return prepared_range{db};
}

refql::result<void> execute_select(prepared_range& plan, refql::select_request<writer, reader> request)
{
    return execute_select(plan.snapshot, request);
}

} // namespace numbers
