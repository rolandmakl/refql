#ifndef REFQL_SQL_RESOLUTION_H
#define REFQL_SQL_RESOLUTION_H

#include <refql/metadata.hpp>
#include <refql/sql/ast/detail/names.hpp>
#include <refql/sql/ast/format.hpp>

namespace refql::sql::ast::detail {

struct resolution_rules
{
    std::string_view backend;
    bool fold_quoted;
    bool fixed_types;
    type_kind integer;
    type_kind real;
    type_kind (*cast_type)(std::string_view);
    syntax grammar;
};

inline std::string lowercase(std::string_view s)
{
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return out;
}

inline bool is_numeric(type_kind k)
{
    return k >= type_kind::smallint && k <= type_kind::numeric;
}

inline bool compatible(type_kind a, type_kind b)
{
    using enum type_kind;
    return a == b || a == null || b == null || a == unknown || b == unknown || (is_numeric(a) && is_numeric(b));
}

class resolver
{
    using kind = type_kind;
    using failure = semantic_error_kind;
    using outcome = refql::expected<resolved_node, semantic_error>;

    resolved_tree output_;
    tree_view tree_;
    const table_metadata& table_;
    std::span<const kind> types_;
    resolution_rules rules_;
    resolution_options options_;
    source_range source_{};

    auto fail(failure why, std::string message) const
    {
        return unexpected(semantic_error{why, source_, std::move(message)});
    }

    auto incompatible() const
    {
        return fail(failure::incompatible_types, "incompatible SQL operand types");
    }

    ast::type type(id index) const { return output_.type(index); }

    outcome resolve(column item)
    {
        if (options_.context == context::column_default)
            return fail(failure::foreign_table_reference, "a default cannot reference a column");
        auto text = tree_.text(item.name);
        auto name = unquote(text);
        if (name == text || rules_.fold_quoted) name = lowercase(name);
        std::optional<std::size_t> match;
        for (std::size_t i = 0; i < table_.columns.size(); ++i) {
            auto field = table_.columns[i].name;
            if (rules_.fold_quoted ? lowercase(field) != name : field != name) continue;
            if (match) return fail(failure::ambiguous_column, "ambiguous column " + name);
            match = i;
        }
        if (!match) return fail(failure::unknown_column, "unknown column " + name);
        auto index = *match;
        auto& field = table_.columns[index];
        if (options_.context == context::generated_column &&
            (rules_.fold_quoted ? name == lowercase(options_.target) : field.name == options_.target))
            return fail(failure::circular_dependency, "generated column references itself");
        if (options_.context == context::generated_column && field.write == column_write::generated)
            return fail(failure::circular_dependency, "generated columns cannot depend on generated columns");
        if (field.name.empty() || field.name.find('\0') != field.name.npos)
            return fail(failure::unknown_column, "invalid persisted name");
        if (types_[index] == kind::unknown)
            return fail(failure::unsupported_backend_feature, "unsupported column type");
        auto& refs = output_.dependencies_;
        if (std::find(refs.begin(), refs.end(), index) == refs.end()) refs.push_back(index);
        return resolved_node{{types_[index], field.nullable}, std::string(field.name)};
    }

    outcome resolve(literal item)
    {
        auto spelling = tree_.text(item.value);
        // A tree can also come from reflection or another parser. Only
        // accept one complete literal, with the destination grammar.
        lexer scan(spelling, rules_.grammar, 1);
        auto token = scan.next();
        if (!token || token->source.length != spelling.size() || spelling.find('\0') != spelling.npos)
            return fail(failure::unsupported_backend_feature, "unsupported literal spelling");
        using k = token_kind;
        if ((item.kind == literal_kind::text && token->kind != k::string) ||
            (item.kind == literal_kind::integer && token->kind != k::integer) ||
            (item.kind == literal_kind::real && token->kind != k::real) ||
            (item.kind == literal_kind::blob && token->kind != k::blob) ||
            (item.kind == literal_kind::boolean && token->kind != k::true_ && token->kind != k::false_) ||
            (item.kind == literal_kind::null && token->kind != k::null_))
            return fail(failure::unsupported_backend_feature, "invalid literal type");
        if (rules_.fixed_types && spelling.find('\\') != spelling.npos)
            return fail(failure::unsupported_backend_feature, "session-dependent string escape");
        switch (item.kind) {
        case literal_kind::null: return resolved_node{{kind::null, true}, "NULL"};
        case literal_kind::boolean:
            return resolved_node{{kind::boolean, false}, word_is(spelling, "TRUE") ? "TRUE" : "FALSE"};
        case literal_kind::integer: {
            auto first = spelling.find_first_not_of('0');
            auto digits = first == spelling.npos ? std::string_view("0") : spelling.substr(first);
            auto type = rules_.integer;
            if (type == kind::integer && (digits.size() > 10 || (digits.size() == 10 && digits > "2147483647")))
                type = kind::bigint;
            if (digits.size() > 19 || (digits.size() == 19 && digits > "9223372036854775807"))
                type = rules_.real;
            return resolved_node{{type, false}, std::string(digits)};
        }
        case literal_kind::real: return resolved_node{{rules_.real, false}, std::string(spelling)};
        case literal_kind::text: return resolved_node{{kind::text, false}, std::string(spelling)};
        case literal_kind::blob: return resolved_node{{kind::blob, false}, std::string(spelling)};
        }
        return incompatible();
    }

    outcome resolve(special item)
    {
        if (options_.context != context::standalone && options_.context != context::column_default)
            return fail(failure::non_deterministic_expression, "current date or time in a persistent expression");
        auto k = item.kind == special_value_kind::current_date ? kind::date :
                 item.kind == special_value_kind::current_time ? kind::time : kind::timestamptz;
        return resolved_node{{rules_.fixed_types ? k : kind::text, false}, {}};
    }

    outcome resolve(cast item)
    {
        auto name = lowercase(tree_.text(item.type));
        auto target = rules_.cast_type(name);
        if (target == kind::unknown)
            return fail(failure::invalid_cast, "unsupported SQL cast target " + name);
        // Collapse only aliases accepted by this backend's exact cast whitelist.
        if (rules_.fixed_types) {
            switch (target) {
            case kind::integer: name = "integer"; break;
            case kind::smallint: name = "smallint"; break;
            case kind::bigint: name = "bigint"; break;
            case kind::boolean: name = "boolean"; break;
            case kind::real: name = "real"; break;
            case kind::double_precision: name = "double precision"; break;
            case kind::numeric: name = "numeric"; break;
            default: break;
            }
        } else if (target == kind::bigint) name = "integer";
        else if (target == kind::double_precision) name = "real";
        auto input = type(item.operand);
        if (rules_.fixed_types && !compatible(input.kind, target) && target != kind::text && input.kind != kind::text
            && !(input.kind == kind::timestamp && target == kind::date))
            return fail(failure::invalid_cast, "unsupported SQL cast");
        // A declared SQLite affinity gives no guarantee of the runtime storage class.
        bool identity = rules_.fixed_types && target == input.kind && target != kind::text &&
                        std::holds_alternative<column>(tree_.node(item.operand).value);
        return resolved_node{{target, input.nullable}, std::move(name), identity};
    }

    outcome resolve(unary item)
    {
        auto t = type(item.operand);
        if (item.operation == unary_operator::logical_not) {
            if (!compatible(t.kind, kind::boolean)) return incompatible();
            t.kind = kind::boolean;
        } else if (!compatible(t.kind, kind::integer) ||
                   (item.operation == unary_operator::bitwise_not && t.kind > kind::bigint))
            return incompatible();
        return resolved_node{t, {}};
    }

    outcome resolve(binary item)
    {
        auto a = type(item.left), b = type(item.right);
        bool nullable = a.nullable || b.nullable;
        auto op = item.operation;
        using enum binary_operator;
        if (!compatible(a.kind, b.kind)) return incompatible();
        if (op == logical_or || op == logical_and) {
            if (!compatible(a.kind, kind::boolean) || !compatible(b.kind, kind::boolean)) return incompatible();
        } else if (op == concat) {
            if (!compatible(a.kind, kind::text) || !compatible(b.kind, kind::text)) return incompatible();
            return resolved_node{{kind::text, nullable}, {}};
        } else if (op < concat) {
            if (!compatible(a.kind, kind::integer) || !compatible(b.kind, kind::integer)) return incompatible();
            auto result = std::max(a.kind, b.kind);
            if (op == modulo && result > kind::bigint && result != kind::numeric) return incompatible();
            if (!rules_.fixed_types && (op == divide || op == modulo)) nullable = true;
            return resolved_node{{result, nullable}, {}};
        }
        return resolved_node{{kind::boolean, nullable}, {}};
    }

    outcome resolve(null_test) { return resolved_node{{kind::boolean, false}, {}}; }

    outcome resolve(between item)
    {
        auto a = type(item.operand), b = type(item.lower), c = type(item.upper);
        if (!compatible(a.kind, b.kind) || !compatible(a.kind, c.kind)) return incompatible();
        return resolved_node{{kind::boolean, a.nullable || b.nullable || c.nullable}, {}};
    }

    outcome resolve(in item)
    {
        if (!item.values.count && !rules_.grammar.empty_in)
            return fail(failure::unsupported_backend_feature, "empty IN list");
        auto operand = type(item.operand);
        bool nullable = item.values.count && operand.nullable;
        for (auto index : tree_.children(item.values)) {
            if (!compatible(operand.kind, type(index).kind)) return incompatible();
            nullable |= type(index).nullable;
        }
        return resolved_node{{kind::boolean, nullable}, {}};
    }

    outcome resolve(case_ item)
    {
        auto test = item.operand ? type(*item.operand).kind : kind::boolean;
        auto result = item.fallback ? type(*item.fallback) : ast::type{kind::null, true};
        auto branches = tree_.children(item.branches);
        for (std::size_t i = 0; i < branches.size(); i += 2) {
            auto value = type(branches[i+1]);
            if (!compatible(type(branches[i]).kind, test) || !compatible(value.kind, result.kind))
                return incompatible();
            result = {std::max(result.kind, value.kind), result.nullable || value.nullable};
        }
        return resolved_node{result, {}};
    }

    outcome resolve(function item)
    {
        auto spelling = tree_.text(item.name);
        auto name = lowercase(spelling);
        auto args = tree_.children(item.arguments);
        auto arity = [&] { return fail(failure::invalid_argument_count, "wrong argument count for " + name); };
        if (name == "sum" || name == "count" || name == "min" || name == "max" || name == "avg")
            return fail(failure::forbidden_aggregate, "aggregate in schema expression");
        if (name == "row_number" || name == "rank" || name == "dense_rank")
            return fail(failure::forbidden_window_function, "window function in schema expression");
        if (name == "random" || name == "now" || name == "randomblob")
            return fail(failure::non_deterministic_expression, "volatile function " + name);

        ast::type result;
        if (!rules_.fixed_types && (name == "json_type" || name == "json_extract")) {
            if (args.size() != 2) return arity();
            if ((type(args[0]).kind != kind::text && type(args[0]).kind != kind::blob) ||
                type(args[1]).kind != kind::text) return incompatible();
            result = {name == "json_type" ? kind::text : kind::unknown, true};
        } else if (rules_.fixed_types && (name.starts_with("json_") || name.starts_with("jsonb_"))) {
            auto doc = name.starts_with("jsonb_") ? kind::jsonb : kind::json;
            auto fn = name.substr(doc == kind::jsonb ? 6 : 5);
            if (fn == "typeof") {
                if (args.size() != 1) return arity();
                result = {kind::text, type(args[0]).nullable};
            } else {
                if (fn != "object_field" && fn != "object_field_text" &&
                    fn != "array_element" && fn != "array_element_text")
                    return fail(failure::unsupported_function, "unsupported JSON function " + name);
                if (args.size() != 2) return arity();
                if (type(args[1]).kind != (fn.starts_with("object") ? kind::text : kind::integer)) return incompatible();
                result = {fn.ends_with("_text") ? kind::text : doc, true};
            }
            if (type(args[0]).kind != doc) return incompatible();
        } else if (rules_.fixed_types && (name == "timezone" || name == "date_trunc")) {
            if (args.size() != 2) return arity();
            auto unit = args[0];
            if (auto cast = std::get_if<ast::cast>(&tree_.node(unit).value)) unit = cast->operand;
            auto literal = std::get_if<ast::literal>(&tree_.node(unit).value);
            if (!literal || type(args[0]).kind != kind::text) return incompatible();
            auto text = tree_.text(literal->value);
            if (name == "timezone") {
                if (text != "'UTC'" || type(args[1]).kind != kind::timestamptz) return incompatible();
            } else if ((text != "'month'" && text != "'year'") || type(args[1]).kind != kind::timestamp)
                return incompatible();
            result = {kind::timestamp, type(args[1]).nullable};
        } else if (!rules_.fixed_types && name == "typeof") {
            if (args.size() != 1) return arity();
            result = {kind::text, false};
        } else if (!rules_.fixed_types && name == "unixepoch" && args.size() == 3) {
            auto literal = [&](auto id) {
                auto item = std::get_if<ast::literal>(&tree_.node(id).value);
                return item ? tree_.text(item->value) : std::string_view{};
            };
            auto start = literal(args[2]);
            if (type(args[0]).kind != kind::bigint || literal(args[1]) != "'unixepoch'"
                || (start != "'start of day'" && start != "'start of month'" && start != "'start of year'"))
                return incompatible();
            result = {kind::bigint, true};
        } else if (name == "coalesce" || name == "nullif") {
            if (args.size() < 2 || (name == "nullif" && args.size() != 2)) return arity();
            result = type(args.front());
            for (auto arg : args.subspan(1)) {
                if (!compatible(result.kind, type(arg).kind)) return incompatible();
                if (name == "coalesce") {
                    result.kind = std::max(result.kind, type(arg).kind);
                    result.nullable &= type(arg).nullable;
                } else result.nullable = true;
            }
        } else if (name == "lower" || name == "upper" || name == "trim" || name == "length" ||
                   name == "replace" || name == "substr" || name == "substring") {
            bool slice = name == "substr" || name == "substring";
            if (slice ? (args.size() < 2 || args.size() > 3) : args.size() != (name == "replace" ? 3u : 1u))
                return arity();
            result = {name == "length" ? rules_.integer : kind::text, false};
            for (std::size_t i = 0; i < args.size(); ++i) {
                auto a = type(args[i]);
                if (slice && i ? (a.kind > kind::bigint || a.kind == kind::boolean) : !compatible(a.kind, kind::text))
                    return incompatible();
                result.nullable |= a.nullable;
            }
        } else if (name == "abs" || name == "round" || name == "floor" || name == "ceil") {
            if (args.size() != 1 && !(name == "round" && args.size() == 2)) return arity();
            result = type(args[0]);
            if (!compatible(result.kind, kind::integer)) return incompatible();
            if (args.size() == 2) {
                if (type(args[1]).kind != rules_.integer) return incompatible();
                if (rules_.fixed_types && (result.kind == kind::real || result.kind == kind::double_precision))
                    return fail(failure::unsupported_backend_feature, "round with precision requires numeric");
                result.nullable |= type(args[1]).nullable;
            }
            if (name != "abs") {
                if (rules_.fixed_types)
                    result.kind = args.size() == 2 || result.kind == kind::numeric ? kind::numeric : kind::double_precision;
                else result.kind = rules_.real;
            }
        } else {
            if (options_.context != context::standalone)
                return fail(failure::unsupported_function, "unrecognized function " + name);
            output_.complete_ = false;
        }
        return resolved_node{result, std::move(name)};
    }

public:
    resolver(tree_view tree, const table_metadata& table, std::span<const kind> types,
             resolution_rules rules, resolution_options options)
        : output_(tree, rules.backend, options.context), tree_(tree), table_(table),
          types_(types), rules_(rules), options_(options) {}

    resolution_result run()
    {
        if (tree_.empty() || types_.size() != table_.columns.size())
            return fail(failure::incompatible_types, "empty tree or incomplete column metadata");
        for (const auto& node : tree_.nodes()) {
            source_ = node.source;
            auto next = std::visit([&](auto item) { return resolve(item); }, node.value);
            if (!next) return unexpected(std::move(next.error()));
            output_.nodes_.push_back(std::move(*next));
        }
        if ((options_.context == context::index_predicate || options_.context == context::check_constraint)
            && !compatible(output_.type(tree_.root()).kind, kind::boolean))
            return incompatible();
        return std::move(output_);
    }
};

inline result<std::string> render(const resolved_tree& expression, std::string_view backend)
{
    if (!expression.complete() || expression.backend() != backend || expression.tree().empty())
        return unexpected(error{-1, -1, "unresolved expression or wrong backend", "render expression"});
    return printer({expression.tree(), &expression}).run();
}

} // namespace refql::sql::ast::detail

#endif // REFQL_SQL_RESOLUTION_H
