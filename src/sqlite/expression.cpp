#include "../sql/resolution.hpp"
#include <refql/sqlite/parser.hpp>
#include <refql/sqlite/connection.hpp>
#include <refql/sql/ast/detail/names.hpp>

#include <unordered_map>

namespace refql::sqlite {
namespace {

namespace ast = sql::ast;
using formulas = std::unordered_map<std::string, std::string_view>;

// Capture only column-level AS (...). Parentheses in CHECKs, type modifiers,
// comments, quoted identifiers and literals cannot terminate a formula.
refql::expected<formulas, ast::parse_error> extract(std::string_view ddl, ast::parse_limits limits)
{
    using k = ast::detail::token_kind;
    if (ddl.size() > limits.max_input_bytes || ddl.size() > ast::id{}.value)
        return unexpected(ast::detail::diagnostic(ddl, {}, ast::parse_error_kind::input_limit_exceeded,
                                                 "SQLite table definition too large"));
    auto rules = detail::expression_rules;
    rules.scan_ddl = true;
    ast::detail::lexer lex(ddl, rules, limits.max_tokens);
    formulas result;
    unsigned depth = 0;
    bool first = false, after_as = false;
    std::string name;
    std::optional<std::size_t> begin;
    for (;;) {
        auto next = lex.next();
        if (!next) return unexpected(std::move(next.error()));
        auto [kind, range] = *next;
        if (kind == k::end_of_input) break;
        if (kind == k::left) {
            if (depth == 1 && after_as)
                begin = range.offset + 1;
            ++depth;
            first = depth == 1;
            after_as = false;
        } else if (kind == k::right) {
            if (!depth) break;
            --depth;
            if (depth == 1 && begin) {
                result.emplace(name, ddl.substr(*begin, range.offset - *begin));
                begin.reset();
            }
            if (!depth) return result;
        } else if (depth == 1) {
            if (kind == k::comma) {
                first = true;
                after_as = false;
            } else if (first) {
                name = ast::detail::unquote(ddl.substr(range.offset, range.length));
                first = false;
            } else {
                after_as = kind == k::as_;
            }
        }
    }
    return unexpected(ast::detail::diagnostic(ddl, {}, ast::parse_error_kind::unsupported_syntax,
                                              "incomplete SQLite table definition"));
}

} // namespace

result<std::vector<ast::schema_expression>> execute_inspect_expressions(
    connection& db, std::string_view table, ast::parse_options options)
{
    auto statement = db.prepare(R"(
        SELECT x.name, x.dflt_value, x.hidden, s.sql
        FROM main.sqlite_schema s JOIN main.pragma_table_xinfo(s.name, 'main') x
        WHERE s.name = ?1 COLLATE NOCASE AND s.type = 'table' ORDER BY x.cid
    )");
    if (!statement) return unexpected(std::move(statement.error()));
    if (auto bound = statement->bind(1, table); !bound) return unexpected(std::move(bound.error()));

    bool found = false;
    std::string ddl;
    std::optional<refql::expected<formulas, ast::parse_error>> generated;
    std::vector<ast::schema_expression> output;
    for (;;) {
        auto row = statement->step();
        if (!row) return unexpected(std::move(row.error()));
        if (!*row) break;
        found = true;
        auto name = (**row).text(0);
        auto value = (**row).nullable_text(1);
        auto hidden = (**row).integer(2);
        if (!name) return unexpected(std::move(name.error()));
        if (!value) return unexpected(std::move(value.error()));
        if (!hidden) return unexpected(std::move(hidden.error()));
        if (*value) {
            output.push_back({std::string(*name), ast::context::column_default, parse_expression(**value, options)});
        } else if (*hidden == 2 || *hidden == 3) {
            if (!generated) {
                auto source = (**row).text(3);
                if (!source) return unexpected(std::move(source.error()));
                ddl.assign(*source);
                generated.emplace(extract(ddl, options.limits));
            }
            auto formula = [&]() -> ast::parse_result {
                if (!*generated) return unexpected(generated->error());
                auto field = (**generated).find(std::string(*name));
                if (field == (**generated).end())
                    return unexpected(ast::detail::diagnostic({}, {}, ast::parse_error_kind::unsupported_syntax,
                                                              "missing SQLite generation expression"));
                return parse_expression(field->second, options);
            };
            output.push_back({std::string(*name), ast::context::generated_column, formula(),
                              *hidden == 2 ? generation_storage::virtual_ : generation_storage::stored});
        }
    }
    if (!found) return unexpected(error{-1, -1, "missing table", "inspect expressions"});
    return output;
}


sql::ast::resolution_result resolve_expression(sql::ast::tree_view tree, const table_definition& table,
                                               sql::ast::resolution_options options)
{
    using kind = sql::ast::type_kind;
    auto target = +[](std::string_view name) {
        if (name == "int" || name == "integer" || name == "bigint") return kind::bigint;
        if (name == "text") return kind::text;
        if (name == "real" || name == "double" || name == "double precision") return kind::double_precision;
        if (name == "numeric") return kind::numeric;
        if (name == "blob") return kind::blob;
        return kind::unknown;
    };
    std::vector<kind> types;
    types.reserve(table.types.size());
    for (auto type : table.types)
        types.push_back(target(sql::ast::detail::lowercase(type)));
    return sql::ast::detail::resolver(tree, table, types,
        {"sqlite", true, false, kind::bigint, kind::double_precision, target, detail::expression_rules}, options).run();
}

result<std::string> render_expression(const sql::ast::resolved_tree& expression)
{
    return sql::ast::detail::render(expression, "sqlite");
}

} // namespace refql::sqlite
