#ifndef REFQL_SQL_JSON_SCHEMA_H
#define REFQL_SQL_JSON_SCHEMA_H

#include <refql/sql/ast/tree.hpp>
#include <string>

namespace refql::sql {

inline bool document_function(std::string_view name)
{
    return name.starts_with("refql_json_") || name.starts_with("refql_jsonb_");
}

// Persistent expressions cannot contain parameters, subqueries or
// connection-local callbacks. The input is the frozen reflection tree.
// Use the same native expression in an index and in its lookup predicate.
inline std::string document_expression(ast::tree_view tree, ast::function f, bool pg, const std::string& doc)
{
    auto name = tree.text(f.name);
    std::string prefix = name.starts_with("refql_jsonb_") ? "jsonb_" : "json_";
    auto op = name.substr(6 + prefix.size());
    std::string path = "'$", item = doc, raw, index_parent;
    for (auto id : tree.children(f.arguments).subspan(1)) {
        auto literal = std::get<ast::literal>(tree.node(id).value);
        auto part = std::string(tree.text(literal.value));
        bool key = literal.kind == ast::literal_kind::text;
        if (pg) {
            index_parent = key ? std::string{} : item;
            auto function = prefix + (key ? "object_field" : "array_element");
            auto args = "(" + item + ", " + (key ? "CAST(" + part + " AS text)" : part) + ")";
            raw = function + "_text" + args;
            item = function + args;
        } else {
            path += key ? ".\"" + part.substr(1, part.size() - 2) + "\"" : "[" + part + "]";
        }
    }
    path += "'";
    if (!pg) raw = "json_extract(" + doc + ", " + path + ")";
    auto kind = pg ? prefix + "typeof(" + item + ")" : "json_type(" + doc + ", " + path + ")";
    auto literal = [pg](std::string value) {
        auto text = "'" + value + "'";
        return pg ? "CAST(" + text + " AS text)" : text;
    };
    // Keep an index lookup on a scalar consistent with the bound path.
    if (!index_parent.empty())
        kind = "(CASE WHEN " + prefix + "typeof(" + index_parent + ") = " + literal("array") +
               " THEN " + kind + " ELSE CAST(NULL AS text) END)";
    if (op == "exists" || op == "null" || op == "kind") {
        auto empty = pg ? (op == "kind" ? "CAST(NULL AS integer)" : "CAST(NULL AS boolean)") : "NULL";
        auto result = "CASE WHEN " + doc + " IS NULL THEN " + empty + " ELSE ";
        if (op == "exists") return result + kind + " IS NOT NULL END";
        if (op == "null") return result + "coalesce(" + kind + " = " + literal("null") + ", FALSE) END";
        result += "CASE " + kind;
        auto branch = [&](const char* name, int n) {
            result += " WHEN " + literal(name) + " THEN " + std::to_string(n);
        };
        branch("null", 1);
        if (pg) {
            branch("boolean", 2);
            branch("number", 3);
            branch("string", 4);
        } else {
            branch("true", 2);
            branch("false", 2);
            branch("integer", 3);
            branch("real", 3);
            branch("text", 4);
        }
        branch("array", 5);
        branch("object", 6);
        return result + " ELSE 0 END END";
    }
    std::string type = op == "text" ? "text" : op == "bool" && pg ? "boolean" :
                       op == "bigint" && pg ? "bigint" : "integer";
    auto accepted = op == "text" ? (pg ? "string" : "text") :
                    op == "bool" ? "boolean" : pg ? "number" : "integer";
    auto valid = !pg && op == "bool" ? kind + " IN ('true', 'false')" : kind + " = " + literal(accepted);
    if (!pg && type == "integer") {
        valid += " AND typeof(" + raw + ") = 'integer'";
        if (op == "int") valid += " AND " + raw + " BETWEEN -2147483648 AND 2147483647";
    }
    // A row-dependent invalid cast avoids constant folding on PostgreSQL.
    // SQLite raises integer overflow only on the selected CASE branch.
    auto fail = pg ? "CAST(" + kind + " AS integer)" : std::string("abs(-9223372036854775808)");
    if (type == "boolean") fail = "(" + fail + " = 0)";
    else if (type != "integer") fail = "CAST(" + fail + " AS " + type + ")";
    auto empty = pg ? "CAST(NULL AS " + type + ")" : "NULL";
    auto value = pg && type == "text" ? raw : "CAST(" + raw + " AS " + type + ")";
    return "CASE WHEN " + kind + " IS NULL OR " + kind + " = " + literal("null") + " THEN " + empty +
           " WHEN " + valid + " THEN " + value + " ELSE " + fail + " END";
}

} // namespace refql::sql

#endif // REFQL_SQL_JSON_SCHEMA_H
