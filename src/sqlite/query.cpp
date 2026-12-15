#include "select.hpp"

#include "identifier.hpp"
#include "state.hpp"

#include <vector>

namespace refql::sqlite {

namespace detail {

// Qualify reads to prevent a missing quoted column becoming a string literal
// on SQLite builds that accept double-quoted strings. Target main like validation.
std::string target(table_metadata table)
{
    return "main." + quote_identifier(table.name);
}

std::string select_sql(table_metadata table, std::span<const projection_term> fields)
{
    std::string projection;
    auto append = [&](const column_metadata& column) {
        if (!projection.empty())
            projection += ", ";
        const auto quoted = quote_identifier(column.name);
        projection += "t." + quoted + " AS " + quoted;
    };
    if (fields.empty()) {
        for (const auto& column : table.columns)
            append(column);
    } else {
        for (auto field : fields)
            append(table.columns[field.field_index]);
    }
    return "SELECT " + projection + " FROM " + target(table) + " AS t";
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

// A leaf pushes one expression. NOT replaces the top. AND/OR combine the
// last two, retaining the original grouping even for mixed operators.
result<std::string> select_statement(table_metadata table, select_description query,
                                      std::size_t max_slots)
{
    const std::size_t paging = query.has_limit + query.has_offset;
    if (paging > max_slots)
        return detail::failure(SQLITE_TOOBIG, "select", "too many parameters");
    max_slots -= paging;

    std::vector<std::string> stack;
    std::size_t slot = 0;
    for (const auto& node : query.predicate) {
        const auto op = node.operation;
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
            if (node.field_index >= table.columns.size())
                return invalid_query("unknown predicate field");
            auto term = "t." + detail::quote_identifier(table.columns[node.field_index].name);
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
                if (symbol.empty() || node.operand_index != slot)
                    return invalid_query("invalid comparison or parameter index");
                term += symbol;
                term += "?" + std::to_string(slot);
            }
            stack.push_back(std::move(term));
        }
    }

    for (auto field : query.projection)
        if (field.field_index >= table.columns.size())
            return invalid_query("unknown projection field");
    auto sql = detail::select_sql(table, query.projection);
    if (stack.size() > 1)
        return invalid_query("uncombined predicates");
    if (!stack.empty())
        sql += " WHERE " + stack.front();

    bool first = true;
    for (const auto& sort : query.ordering) {
        if (sort.field_index >= table.columns.size())
            return invalid_query("unknown ordering field");
        sql += first ? " ORDER BY t." : ", t.";
        first = false;
        sql += detail::quote_identifier(table.columns[sort.field_index].name);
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
    auto sql = select_statement(request.table, request.query, max_slots);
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
    auto stmt = open_select(db, {request.table, request.query, request.write});
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    return detail::read_all(*stmt, request.read);
}

} // namespace refql::sqlite
