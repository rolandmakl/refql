#include "../sql/resolution.hpp"
#include <refql/postgres/parser.hpp>
#include <refql/postgres/codec.hpp>

namespace refql::postgres {

result<std::vector<sql::ast::schema_expression>> execute_inspect_expressions(
    connection& db, std::string_view table, sql::ast::parse_options options)
{
    using sql::ast::context;
    parameter_list params;
    if (auto bound = bind_value(params, 1, std::string(table)); !bound)
        return unexpected(std::move(bound.error()));
    if (auto bound = bind_value(params, 2, std::string(db.schema())); !bound)
        return unexpected(std::move(bound.error()));
    auto rows = db.execute(R"(
        SELECT a.attname::text, a.attgenerated <> '',
               pg_catalog.pg_get_expr(d.adbin, d.adrelid, false)
        FROM pg_catalog.pg_class t
        JOIN pg_catalog.pg_namespace n ON n.oid = t.relnamespace
        LEFT JOIN pg_catalog.pg_attribute a ON a.attrelid = t.oid AND a.attnum > 0
            AND NOT a.attisdropped AND a.attidentity = '' AND a.atthasdef
        LEFT JOIN pg_catalog.pg_attrdef d ON d.adrelid = t.oid AND d.adnum = a.attnum
        WHERE t.relname::text = $1 AND n.nspname::text = $2 AND t.relkind IN ('r','p')
        ORDER BY a.attnum
    )", params);
    if (!rows) return unexpected(std::move(rows.error()));
    if (!rows->row_count()) return unexpected(error{-1, -1, "missing table", "inspect expressions"});
    std::vector<sql::ast::schema_expression> output;
    output.reserve(rows->row_count());
    for (int i = 0; i < rows->row_count(); ++i) {
        auto row = rows->row(i);
        if (!row) return unexpected(std::move(row.error()));
        auto name = read_value<std::optional<std::string>>(*row, 0);
        if (!name) return unexpected(std::move(name.error()));
        if (!*name) continue;
        auto generated = read_value<bool>(*row, 1);
        if (!generated) return unexpected(std::move(generated.error()));
        auto text = read_value<std::string>(*row, 2);
        if (!text) return unexpected(std::move(text.error()));
        output.push_back({std::move(**name), *generated ? context::generated_column : context::column_default,
                          parse_expression(*text, options)});
    }
    return output;
}


sql::ast::resolution_result resolve_expression(sql::ast::tree_view tree, const table_definition& table,
                                               sql::ast::resolution_options options)
{
    using kind = sql::ast::type_kind;
    auto target = +[](std::string_view name) {
        if (name == "int" || name == "integer" || name == "int4") return kind::integer;
        if (name == "smallint" || name == "int2") return kind::smallint;
        if (name == "bigint" || name == "int8") return kind::bigint;
        if (name == "boolean" || name == "bool") return kind::boolean;
        if (name == "text") return kind::text;
        if (name == "real" || name == "float4") return kind::real;
        if (name == "double precision" || name == "float8") return kind::double_precision;
        if (name == "numeric" || name == "decimal") return kind::numeric;
        if (name == "bytea") return kind::blob;
        if (name == "date") return kind::date;
        if (name == "time") return kind::time;
        if (name == "timestamp") return kind::timestamp;
        if (name == "timestamptz") return kind::timestamptz;
        return kind::unknown;
    };
    std::vector<kind> types;
    types.reserve(table.types.size());
    for (auto type : table.types) {
        switch (type) {
        case data_type::smallint: types.push_back(kind::smallint); break;
        case data_type::integer: types.push_back(kind::integer); break;
        case data_type::bigint: types.push_back(kind::bigint); break;
        case data_type::real: types.push_back(kind::real); break;
        case data_type::double_precision: types.push_back(kind::double_precision); break;
        case data_type::numeric: types.push_back(kind::numeric); break;
        case data_type::boolean: types.push_back(kind::boolean); break;
        case data_type::json: types.push_back(kind::json); break;
        case data_type::jsonb: types.push_back(kind::jsonb); break;
        case data_type::text: types.push_back(kind::text); break;
        case data_type::bytea: types.push_back(kind::blob); break;
        case data_type::date: types.push_back(kind::date); break;
        case data_type::time: types.push_back(kind::time); break;
        case data_type::timestamp: types.push_back(kind::timestamp); break;
        case data_type::timestamptz: types.push_back(kind::timestamptz); break;
        default: types.push_back(kind::unknown);
        }
    }
    return sql::ast::detail::resolver(tree, table, types,
        {"postgres", false, true, kind::integer, kind::numeric, target, detail::expression_rules}, options).run();
}

result<std::string> render_expression(const sql::ast::resolved_tree& expression)
{
    return sql::ast::detail::render(expression, "postgres");
}

} // namespace refql::postgres
