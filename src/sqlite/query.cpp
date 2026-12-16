#include "select.hpp"

#include "aggregate.hpp"
#include "identifier.hpp"
#include "state.hpp"

#include <algorithm>
#include <vector>

namespace refql::sqlite {

namespace detail {

// Qualify reads to prevent a missing quoted column becoming a string literal
// on SQLite builds that accept double-quoted strings. Target main like validation.
std::string target(table_metadata table)
{
    return "main." + quote_identifier(table.name);
}

static std::string alias(std::size_t source)
{
    return source == 0 ? "t" : "t" + std::to_string(source);
}

static std::string qualified(std::span<const source_description> sources, column_ref column)
{
    auto& table = sources[column.source_index].table;
    return alias(column.source_index) + "." + quote_identifier(table.columns[column.field_index].name);
}

static std::string expression_sql(std::span<const source_description> sources, projection_term term)
{
    if (term.aggregate == aggregate_kind::count_rows)
        return aggregate_sql(term, {});
    auto column = qualified(sources, term.column);
    return term.aggregate == aggregate_kind::none ? column : aggregate_sql(term, column);
}

static std::string select_sql(std::span<const source_description> sources,
                              std::span<const projection_term> fields)
{
    std::string projection;
    auto append = [&](projection_term term) {
        if (!projection.empty())
            projection += ", ";
        const auto column = term.column;
        if (term.aggregate != aggregate_kind::none) {
            projection += expression_sql(sources, term);
            return;
        }
        const auto& table = sources[column.source_index].table;
        auto quoted = quote_identifier(table.columns[column.field_index].name);
        projection += alias(column.source_index) + "." + quoted + " AS " + quoted;
    };
    const auto& root = sources.front().table;
    if (fields.empty()) {
        for (std::size_t i = 0; i < root.columns.size(); ++i)
            append({{0, i}});
    } else {
        for (auto field : fields)
            append(field);
    }
    return "SELECT " + projection + " FROM " + target(root) + " AS t";
}

std::string select_sql(table_metadata table)
{
    const source_description root{table};
    return select_sql({&root, 1}, {});
}

result<void> read_all(statement& stmt, operation_callback<const row_view> read)
{
    for (;;) {
        auto row = stmt.step();
        if (!row)
            return std::unexpected(std::move(row.error()));
        if (!*row)
            return {};
        if (auto decoded = read(**row); !decoded)
            return decoded;
    }
}

} // namespace detail

namespace {

using enum expression_op;

std::string_view comparison_sql(expression_op op)
{
    switch (op) {
    case equal:         return " = ";
    case not_equal:     return " <> ";
    case less:          return " < ";
    case less_equal:    return " <= ";
    case greater:       return " > ";
    case greater_equal: return " >= ";
    default:            return {};
    }
}

std::unexpected<error> invalid_query(const char* message)
{
    return detail::failure(SQLITE_MISUSE, "select", message);
}

result<std::string> select_statement(select_description query, std::size_t max_slots)
{
    const auto sources = query.sources;
    if (sources.empty() || query.joins.size() != sources.size() - 1)
        return invalid_query("expected one join per additional source");
    const bool grouped = !query.grouping.empty();
    if ((!query.joins.empty() || grouped) && query.projection.empty())
        return invalid_query("joined or grouped SELECT requires a projection");
    if (!grouped && !query.having.empty())
        return invalid_query("HAVING requires grouping keys");
    auto valid = [&](column_ref column) {
        return column.source_index < sources.size()
            && column.field_index < sources[column.source_index].table.columns.size();
    };
    for (auto key : query.grouping) {
        if (!valid(key) || std::ranges::count(query.grouping, key) != 1)
            return invalid_query("unknown or duplicate grouping key");
    }
    auto valid_expression = [&](projection_term term, bool after_grouping) {
        if (!detail::valid_projection(term))
            return false;
        if (term.aggregate != aggregate_kind::count_rows && !valid(term.column))
            return false;
        return !after_grouping || term.aggregate != aggregate_kind::none
            || std::ranges::contains(query.grouping, term.column);
    };
    const bool aggregated = !query.projection.empty()
        && query.projection.front().aggregate != aggregate_kind::none;
    if (!grouped && aggregated && !query.ordering.empty())
        return invalid_query("ungrouped aggregates cannot order by a source field");
    for (auto field : query.projection) {
        if (!valid_expression(field, grouped)
            || (!grouped && (field.aggregate != aggregate_kind::none) != aggregated))
            return invalid_query("invalid projection or ungrouped bare field");
    }
    auto sql = detail::select_sql(sources, query.projection);
    std::size_t next = 1;
    for (const auto& join : query.joins) {
        const auto fk = join.foreign_key;
        const auto key = join.target;
        if (!valid(fk) || !valid(key)
            || !((fk.source_index == next && key.source_index < next)
                || (key.source_index == next && fk.source_index < next)))
            return invalid_query("join must connect the next source to a previous source");

        const auto& reference = sources[fk.source_index].table.columns[fk.field_index].reference;
        const auto& parent = sources[key.source_index].table;
        if (!reference || reference->table != parent.name
            || reference->column != parent.columns[key.field_index].name)
            return invalid_query("join does not match the foreign key");

        switch (join.kind) {
        case join_kind::inner: sql += " INNER JOIN "; break;
        case join_kind::left:  sql += " LEFT JOIN "; break;
        default: return invalid_query("unknown join kind");
        }
        // Put the referenced key first so its collation governs equality.
        sql += detail::target(sources[next].table) + " AS " + detail::alias(next)
            + " ON " + detail::qualified(sources, key) + " = " + detail::qualified(sources, fk);
        ++next;
    }
    const std::size_t paging = query.has_limit + query.has_offset;
    if (paging > max_slots)
        return detail::failure(SQLITE_TOOBIG, "select", "too many parameters");
    max_slots -= paging;

    // WHERE and HAVING use separate postfix stacks but share a parameter sequence.
    std::size_t slot = 0;
    auto predicate = [&](std::span<const expression_node> nodes, bool having) -> result<void> {
        std::vector<std::string> stack;
        for (const auto& node : nodes) {
            const auto op = node.operation;
            const bool logical = op == logical_not || op == logical_and || op == logical_or;
            if (logical && (node.aggregate != aggregate_kind::none || node.input != aggregate_input::none))
                return invalid_query("logical operator cannot carry an aggregate");
            if ((logical || op == is_null || op == is_not_null || (op == in && !node.operand_count))
                && (node.operand_index || node.operand_count))
                return invalid_query("unexpected predicate parameter");
            if (op == logical_not) {
                if (stack.empty())
                    return invalid_query("missing NOT operand");
                stack.back() = "(NOT " + stack.back() + ")";
            } else if (op == logical_and || op == logical_or) {
                if (stack.size() < 2)
                    return invalid_query("missing logical operand");
                auto right = std::move(stack.back());
                stack.pop_back();
                stack.back() = "(" + stack.back() + (op == logical_and ? " AND " : " OR ") + right + ")";
            } else {
                if ((!having && node.aggregate != aggregate_kind::none)
                    || !valid_expression(node.expression(), having))
                    return invalid_query("invalid predicate expression");
                auto term = detail::expression_sql(sources, node.expression());
                if (op == is_null || op == is_not_null) {
                    term += op == is_null ? " IS NULL" : " IS NOT NULL";
                } else if (op == in) {
                    if (node.operand_count == 0) {
                        // Empty membership is false even when the column is NULL.
                        term = "0";
                    } else {
                        if (node.operand_count > max_slots - slot)
                            return detail::failure(SQLITE_TOOBIG, "select", "too many parameters");
                        if (node.operand_index != slot + 1)
                            return invalid_query("invalid membership parameter index");
                        term += " IN (";
                        for (std::size_t i = 0; i < node.operand_count; ++i) {
                            if (i)
                                term += ", ";
                            term += "?" + std::to_string(++slot);
                        }
                        term += ")";
                    }
                } else {
                    const auto symbol = comparison_sql(op);
                    if (slot == max_slots)
                        return detail::failure(SQLITE_TOOBIG, "select", "too many parameters");
                    ++slot;
                    if (symbol.empty() || node.operand_count != 1 || node.operand_index != slot)
                        return invalid_query("invalid comparison or parameter index");
                    term += symbol;
                    term += "?" + std::to_string(slot);
                }
                stack.push_back(std::move(term));
            }
        }

        if (stack.size() > 1)
            return invalid_query("uncombined predicates");
        if (!stack.empty())
            sql += (having ? " HAVING " : " WHERE ") + stack.front();
        return {};
    };

    if (auto status = predicate(query.predicate, false); !status)
        return std::unexpected(std::move(status.error()));
    if (grouped) {
        sql += " GROUP BY ";
        for (std::size_t i = 0; i < query.grouping.size(); ++i) {
            if (i)
                sql += ", ";
            sql += detail::qualified(sources, query.grouping[i]);
        }
        if (auto status = predicate(query.having, true); !status)
            return std::unexpected(std::move(status.error()));
    }

    bool first = true;
    for (const auto& sort : query.ordering) {
        if ((!grouped && sort.aggregate != aggregate_kind::none)
            || !valid_expression(sort.expression(), grouped))
            return invalid_query("invalid ordering expression");
        sql += first ? " ORDER BY " : ", ";
        first = false;
        sql += detail::expression_sql(sources, sort.expression());
        switch (sort.direction) {
        case sort_direction::ascending:  sql += " ASC"; break;
        case sort_direction::descending: sql += " DESC"; break;
        default: return invalid_query("invalid sort direction");
        }
    }
    if (query.has_limit)
        sql += " LIMIT ?" + std::to_string(++slot);
    else if (query.has_offset)
        sql += " LIMIT -1"; // SQLite requires LIMIT before a standalone offset.
    if (query.has_offset)
        sql += " OFFSET ?" + std::to_string(++slot);
    return sql;
}

} // namespace

result<statement> open_select(connection& db, open_select_request<statement> request)
{
    if (!db.handle())
        return invalid_query("connection is closed");
    const auto max_slots = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    auto sql = select_statement(request.query, max_slots);
    if (!sql)
        return std::unexpected(std::move(sql.error()));
    auto stmt = db.prepare(*sql);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    if (auto bound = request.write(*stmt); !bound)
        return std::unexpected(std::move(bound.error()));
    return stmt;
}

result<std::optional<row_view>> next_row(statement& cursor)
{
    return cursor.step();
}

result<void> close_cursor(statement& cursor)
{
    return cursor.finalize();
}

result<void> execute_select(connection& db, select_request<statement, row_view> request)
{
    auto stmt = open_select(db, {request.query, request.write});
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    return detail::read_all(*stmt, request.read);
}

} // namespace refql::sqlite
