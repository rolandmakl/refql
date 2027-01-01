#ifndef REFQL_SQL_TEMPORAL_SCHEMA_H
#define REFQL_SQL_TEMPORAL_SCHEMA_H

#include <refql/sql/ast/tree.hpp>
#include "builder.hpp"

namespace refql::sql {

// The schema subset consists of unary operations on whole-second
// columns. DDL and qualified query fragments must emit the same syntax.
// These names exist only in the reflection tree, never in the database.
inline bool calendar_function(std::string_view name)
{
    return name == "utc_date" || name == "utc_month" || name == "utc_year";
}

inline void append_schema_fragment(builder& out, ast::tree_view tree, bool pg, auto column)
{
    auto nodes = tree.nodes();
    std::size_t offset = 0;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto& current = nodes[i];
        if (!std::holds_alternative<ast::column>(current.value)) continue;
        auto range = current.source;
        std::string_view name;
        if (i + 1 < nodes.size()) {
            auto f = std::get_if<ast::function>(&nodes[i+1].value);
            if (f && calendar_function(tree.text(f->name))) {
                name = tree.text(f->name);
                range = nodes[i+1].source;
            }
        }
        out.append(tree.source().substr(offset, range.offset - offset));
        if (name.empty()) column(current);
        else if (pg) {
            out.append("CAST(");
            if (name != "utc_date")
                out.append("date_trunc(CAST(").append(name == "utc_month" ? "'month'" : "'year'").append(" AS text), ");
            out.append("timezone(CAST('UTC' AS text), ");
            column(current);
            out.append(name == "utc_date" ? ") AS date)" : ")) AS date)");
        } else {
            out.append("(unixepoch(");
            column(current);
            out.append(", 'unixepoch', 'start of ")
                .append(name == "utc_month" ? "month" : name == "utc_year" ? "year" : "day")
                .append("') / 86400)");
        }
        offset = range.offset + range.length;
    }
    out.append(tree.source().substr(offset));
}

} // namespace refql::sql

#endif // REFQL_SQL_TEMPORAL_SCHEMA_H
