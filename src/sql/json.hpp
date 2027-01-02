#ifndef REFQL_SQL_JSON_H
#define REFQL_SQL_JSON_H

#include <refql/sql/ast/statement.hpp>
#include "builder.hpp"
#include <vector>

namespace refql::sql {

constexpr bool json_operation(ast::value_operation op)
{
    return op >= ast::value_operation::json_value && op <= ast::value_operation::json_convert;
}

constexpr bool json_argument(ast::value_operation op)
{
    using enum ast::value_operation;
    return op == json_set || op == json_insert || op == json_replace || op == json_append || op == json_array_insert;
}

inline bool valid_json(const ast::scalar_node& node)
{
    using enum ast::value_operation;
    using enum ast::aggregate_input;
    auto op = node.operation;
    auto type = node.domain;
    auto extra = 1u + json_argument(op);
    if (node.arguments < extra || node.arguments - extra > 64) return false;
    auto depth = node.arguments - extra;
    auto child = &node - node.links.first;
    auto input = child->domain;
    if (!ast::document_domain(input)) return false;
    for (unsigned i = 0; i < depth; ++i) {
        child += child->links.next;
        if (child->operation != parameter || (child->domain != text && child->domain != i32)) return false;
    }
    auto scalar = [](auto d) { return (d >= i8 && d <= real64) || d == text || d == boolean; };
    switch (op) {
    case json_value: return scalar(type);
    case json_at: return type == json_text;
    case json_exists: case json_is_null: return type == boolean;
    case json_type: return type == json_category;
    case json_array_length: return type == i64;
    case json_convert: return !depth && ast::document_domain(type);
    case json_remove: return depth && type == input;
    default:
        if (!depth && op != json_append) return false;
        if (op == json_array_insert && child->domain != i32) return false;
        if (op == json_insert && child->domain != text) return false;
        child += child->links.next;
        return type == input && (scalar(child->domain) || ast::document_domain(child->domain));
    }
}

// Keys and indexes have different SQL types. In particular, object key
// "0" must never resolve to the first element of an array.
struct json_steps
{
    std::string path = "'$'";
    std::string parent;
    std::string target = "j.doc";
    std::string extracted;
    std::string index_parent;
    std::string parent_index_parent;
    std::string array = "ARRAY[";
    std::string last;
    bool index = false;

    void add(std::string_view parameter, bool numeric, bool pg)
    {
        index = numeric;
        last = parameter;
        if (pg) {
            parent = target;
            parent_index_parent = std::move(index_parent);
            index_parent = numeric ? parent : std::string{};
            extracted = "(" + parent + " ->> " + last + ")";
            target = "(" + parent + " -> " + last + ")";
            if (array.size() > 6) array += ",";
            array += "(" + last + ")::text";
        } else {
            parent = path;
            path += numeric ? "||'['||" + last + "||']'" : "||'.\"'||" + last + "||'\"'";
        }
    }
};

// These callbacks return the checked domain directly. SQLite's -> keeps
// quotes, boolean tokens and number spelling. jsonb_extract returns BLOB
// for containers, so only a JSON string can reach the callback as TEXT.
constexpr const char* sqlite_json_check(ast::aggregate_input domain, sqlite_json_support support)
{
    using enum ast::aggregate_input;
    if (support == sqlite_json_support::legacy) return nullptr;
    switch (domain) {
    case i8: return "refql_json_i8";
    case u8: return "refql_json_u8";
    case i16: return "refql_json_i16";
    case u16: return "refql_json_u16";
    case i32: return "refql_json_i32";
    case u32: return "refql_json_u32";
    case i64: return "refql_json_i64";
    case u64: return "refql_json_u64";
    case text: return support == sqlite_json_support::binary ? "refql_json_text" : nullptr;
    default: return nullptr;
    }
}

inline std::string postgres_json_integer(const std::string& value, std::string_view type)
{
    // A JSON number has none of these delimiters. A string, object or
    // array starts with one, so only an empty token reaches the failing
    // cast. Never echo the rejected payload in a PostgreSQL diagnostic.
    // Keep 'null' distinct from the JSON string "null" and retain the
    // integer input function's rejection of fractional/exponent syntax.
    auto token = "(" + value + ")::text COLLATE \"C\"";
    for (char delimiter : {'"', '{', '['})
        token = "split_part(" + token + ",'" + delimiter + "',1)";
    return "NULLIF(" + token + ",'null')::" + std::string(type);
}

inline std::string json_read(ast::value_operation op, ast::aggregate_input type, bool pg,
                             bool binary, const json_steps& steps, std::string_view sql_type, const std::string& doc,
                             sqlite_json_support support = {})
{
    using enum ast::value_operation;
    using enum ast::aggregate_input;
    std::string value = pg ? steps.target : "(" + doc + " -> (" + steps.path + "))";
    // PostgreSQL permits scalar JSONB -> 0 and returns that scalar.
    // An index only addresses an array here. It suffices to check the
    // last step since a scalar cannot lead to another container.
    if (pg && steps.index)
        value = "(CASE WHEN " + std::string(binary ? "jsonb_typeof(" : "json_typeof(") +
                steps.index_parent + ")='array' THEN " + value + " END)";
    if (op == json_value && !pg) {
        if (auto check = sqlite_json_check(type, support)) {
            auto token = type == text ? "jsonb_extract(" + doc + "," + steps.path + ")" : value;
            return std::string(check) + "(" + token + ")";
        }
    }
    // A raw PostgreSQL JSON root may include surrounding whitespace.
    // Keep its original type inspection and scalar extraction.
    const bool raw_root = pg && !binary && steps.last.empty();
    if (op == json_value && pg && !binary && !raw_root && type >= i8 && type <= u64)
        return postgres_json_integer(value, sql_type);
    auto kind = pg ? (binary ? "jsonb_typeof(" : "json_typeof(") + value + ")"
                   : "json_type(" + doc + "," + steps.path + ")";
    auto sql_null = "CASE WHEN " + doc + " IS NULL THEN NULL ";
    if (op == json_at) return value + (pg && binary ? "::json" : "");
    if (op == json_exists) return sql_null + "ELSE " + kind + " IS NOT NULL END";
    if (op == json_is_null) return sql_null + "ELSE COALESCE(" + kind + "='null',FALSE) END";
    if (op == json_type)
        return sql_null + "ELSE CASE " + kind +
            " WHEN 'null' THEN 1 WHEN 'true' THEN 2 WHEN 'false' THEN 2 WHEN 'boolean' THEN 2"
            " WHEN 'integer' THEN 3 WHEN 'real' THEN 3 WHEN 'number' THEN 3 WHEN 'text' THEN 4"
            " WHEN 'string' THEN 4 WHEN 'array' THEN 5 WHEN 'object' THEN 6 ELSE 0 END END";
    if (op == json_value && type == boolean && !raw_root) {
        auto token = pg ? "(" + value + ")::text COLLATE \"C\"" : kind;
        // Only a wrong kind needs another lookup for the PG diagnostic.
        auto fail = pg ? "(('invalid JSON type '||" + kind + ")::integer)::text::boolean" : "json('')";
        // SQLite columns named TRUE or FALSE shadow the boolean literals.
        auto choices = pg ? " WHEN 'true' THEN TRUE WHEN 'false' THEN FALSE"
                          : " WHEN 'true' THEN 1 WHEN 'false' THEN 0";
        return "CASE COALESCE(" + token + ",'null')" + choices + " WHEN 'null' THEN NULL ELSE " + fail + " END";
    }
    // Check the expected type first. Missing and null values need a
    // separate branch, but successful extraction only inspects the kind once.
    auto result = "CASE WHEN " + kind;
    if (op == json_array_length) {
        result += "='array' THEN ";
        result += pg ? (binary ? "jsonb_array_length(" : "json_array_length(") + value + ")::bigint"
                     : "json_array_length(" + doc + "," + steps.path + ")";
    } else {
        if (type == boolean) result += pg ? "='boolean'" : " IN ('true','false')";
        else if (type == text) result += pg ? "='string'" : "='text'";
        else if (pg) result += "='number'";
        else result += type <= u64 ? "='integer'" : " IN ('integer','real')";
        if (pg) {
            auto raw = steps.extracted.empty() ? "(" + value + " #>> '{}')" : steps.extracted;
            result += " THEN " + raw + "::" + std::string(sql_type);
        }
        else {
            auto raw = "json_extract(" + doc + "," + steps.path + ")";
            result += " THEN " + (type == real32 || type == real64 ? "CAST(" + raw + " AS REAL)" : raw);
        }
    }
    result += " WHEN " + kind + " IS NULL OR " + kind + "='null' THEN NULL";
    if (!pg) return result + " ELSE json('') END";
    // Make the diagnostic depend on the input so the planner cannot
    // evaluate a failing constant in a dead branch.
    return result + " ELSE (('invalid JSON type '||" + kind + ")::integer)::text::" + std::string(sql_type) + " END";
}

inline std::string json_change(ast::value_operation op, ast::aggregate_input input, bool pg,
                               const json_steps& s, ast::aggregate_input argument)
{
    using enum ast::value_operation;
    using enum ast::aggregate_input;
    const bool binary = input == json_binary;
    const bool append = op == json_append;
    const bool has_value = json_argument(op);
    const bool indexed = !append && s.index;
    const std::string doc = pg && !binary ? "j.doc::jsonb" : "j.doc";
    const auto container = pg ? (append ? s.target : s.parent) : (append ? s.path : s.parent);
    auto kind = pg ? "jsonb_typeof((" + container + ")::jsonb)" : "json_type(j.doc," + container + ")";
    auto array_size = pg ? "jsonb_array_length((" + container + ")::jsonb)" : "json_array_length(j.doc," + container + ")";
    std::string result = "CASE WHEN j.doc IS NULL";
    if (has_value) result += " OR j.v IS NULL";
    result += " THEN NULL WHEN ";
    const auto& indexed_parent = append ? s.index_parent : s.parent_index_parent;
    if (pg && !indexed_parent.empty())
        result += "jsonb_typeof((" + indexed_parent + ")::jsonb)<>'array' OR ";
    result += kind + " IS NULL THEN " + doc;
    result += " WHEN " + kind + (indexed || append ? "<>'array'" : "<>'object'");
    result += pg ? " THEN ('invalid JSON container '||" + kind + ")::jsonb" : " THEN json('')";
    if (indexed)
        result += " WHEN " + s.last + (op == json_array_insert ? ">" : ">=") + array_size + " THEN " + doc;
    result += " ELSE ";
    if (pg) {
        auto path = s.array + "]::text[]";
        std::string val = "to_jsonb(j.v)";
        if (op == json_insert)
            return "(" + result + "CASE WHEN " + s.target + " IS NOT NULL THEN " + doc +
                " ELSE jsonb_insert(" + doc + "," + path + "," + val + ") END END)" + (binary ? "" : "::json");
        if (op == json_remove) result += "(" + doc + " #- " + path + ")";
        else if (op == json_array_insert)
            result += "jsonb_insert(" + doc + "," + path + "," + val + ")";
        else {
            if (append) val = "((" + s.target + ")::jsonb || jsonb_build_array(j.v))";
            if (append && s.parent.empty()) result += val;
            else result += "jsonb_set(" + doc + "," + path + "," + val + (op == json_replace ? ",false)" : ",true)");
        }
        return "(" + result + " END)" + (binary ? "" : "::json");
    }
    std::string fn = binary ? "jsonb_" : "json_";
    std::string val = "j.v";
    if (ast::document_domain(argument)) val = "json(j.v)";
    if (argument == boolean) val = "json(CASE j.v WHEN 1 THEN 'true' ELSE 'false' END)";
    if (op == json_array_insert) {
        // SQLite's json_insert never shifts array elements. Rebuild only
        // this array in index order, retaining the JSON type of each item.
        auto arr = "(SELECT json_group_array(json(x)) FROM (SELECT 2*e.key AS pos,"
            " j.doc -> (" + container + "||'['||e.key||']') AS x FROM json_each(j.doc," + container +
            ") e UNION ALL SELECT 2*" + s.last + "-1," +
            (ast::document_domain(argument) || argument == boolean ? val : "json_quote(j.v)") + " ORDER BY pos))";
        result += fn + "set(j.doc," + container + ",json(" + arr + "))";
    } else {
        result += fn + (op == json_remove ? "remove" : op == json_insert || append ? "insert" :
                        op == json_replace ? "replace" : "set") + "(j.doc," + s.path;
        if (append) result += "||'[#]'";
        if (has_value) result += "," + val;
        result += ")";
    }
    return result + " END";
}

// The flat traversal records only the start offset of each immediate
// child. Nested JSON calls consume their own offsets before the parent.
inline void finish_json(builder& out, const ast::scalar_node& node, bool pg, std::vector<std::size_t>& offsets,
                        std::string_view sql_type)
{
    using enum ast::value_operation;
    auto start = offsets.size() - node.arguments;
    auto arg = [&](std::size_t i) { return out.take_suffix(offsets[start + i]); };
    auto op = node.operation;
    auto count = node.arguments - json_argument(op);
    auto replacement = json_argument(op) ? arg(count) : std::string{};
    auto* child = &node - node.links.first;
    auto input = child->domain;
    bool simple = op <= json_array_length && child->operation == field;
    json_steps path;
    std::string source = "j.doc";
    if (simple) {
        auto end = count == 1 ? out.size() : offsets[start + 1];
        source = out.slice(offsets[start], end - offsets[start]);
        path.target = source;
    }
    for (std::size_t i = 1; i < count; ++i) {
        child += child->links.next;
        auto at = offsets[start + i];
        auto end = i + 1 == count ? out.size() : offsets[start + i + 1];
        path.add(out.slice(at, end - at), child->domain == ast::aggregate_input::i32, pg);
    }
    if (json_argument(op)) child += child->links.next;
    if (count > 1) out.truncate(offsets[start + 1]);
    auto doc = arg(0);
    offsets.resize(start);
    if (op == json_convert) {
        if (pg) out.append("(").append(doc).append(")::").append(sql_type);
        else out.append(node.domain == ast::aggregate_input::json_binary ? "jsonb(" : "json(").append(doc).append(")");
        return;
    }
    auto expression = op <= json_array_length ?
        json_read(op, node.domain, pg, input == ast::aggregate_input::json_binary, path, sql_type, source, out.json_support) :
        json_change(op, input, pg, path, child->domain);
    if (simple) {
        out.append("(").append(expression).append(")");
        return;
    }
    out.append("(SELECT ").append(expression).append(" FROM (SELECT ").append(doc).append(" AS doc");
    if (!replacement.empty()) out.append(",").append(replacement).append(" AS v");
    out.append(pg ? " OFFSET 0) AS j)" : " LIMIT -1 OFFSET 0) AS j)");
}

} // namespace refql::sql

#endif // REFQL_SQL_JSON_H
