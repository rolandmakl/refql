#ifndef REFQL_SQL_AST_FORMAT_H
#define REFQL_SQL_AST_FORMAT_H

#include <refql/sql/ast/comparison.hpp>

namespace refql::sql::ast {

namespace detail {

inline constexpr std::string_view binary_symbols[]{
    "+", "-", "*", "/", "%", "||", "=", "<>", "<", "<=", ">", ">=", "AND", "OR"
};
inline constexpr std::string_view unary_symbols[]{"+", "-", "NOT ", "~"};
inline constexpr std::string_view special_names[]{"CURRENT_DATE", "CURRENT_TIME", "CURRENT_TIMESTAMP"};

constexpr void quote(std::string& out, std::string_view name, char delimiter)
{
    out += delimiter;
    for (char c : name) {
        if (c == delimiter) out += c;
        out += c;
    }
    out += delimiter;
}

// Only the renderer supplies resolved symbols. Raw formatting is diagnostic.
class printer
{
    cursor input_;
    std::string out_;

    void append(id index)
    {
        auto spelling = [&](text_id text) { return input_.spelling(index, text); };
        auto list = [&](child_range range) {
            out_ += '(';
            bool first = true;
            for (id child : input_.tree.children(range)) {
                if (!first) out_ += ", ";
                append(child);
                first = false;
            }
            out_ += ')';
        };
        visit(input_.tree, index, [&]<class T>(const T& n) {
            if constexpr (std::same_as<T, column>) {
                if (input_.resolved) quote(out_, spelling(n.name), '"');
                else out_ += spelling(n.name);
            } else if constexpr (std::same_as<T, literal>) {
                out_ += spelling(n.value);
            } else if constexpr (std::same_as<T, special>) {
                out_ += special_names[static_cast<unsigned>(n.kind)];
            } else if constexpr (std::same_as<T, function>) {
                out_ += spelling(n.name);
                list(n.arguments);
            } else if constexpr (std::same_as<T, cast>) {
                out_ += "CAST(";
                append(n.operand);
                out_ += " AS ";
                out_ += spelling(n.type);
                out_ += ')';
            } else if constexpr (std::same_as<T, case_>) {
                out_ += "CASE";
                if (n.operand) { out_ += ' '; append(*n.operand); }
                auto branches = input_.tree.children(n.branches);
                for (std::size_t i = 0; i < branches.size(); i += 2) {
                    out_ += " WHEN ";
                    append(branches[i]);
                    out_ += " THEN ";
                    append(branches[i + 1]);
                }
                if (n.fallback) { out_ += " ELSE "; append(*n.fallback); }
                out_ += " END";
            } else {
                out_ += '(';
                if constexpr (std::same_as<T, binary>) {
                    append(n.left);
                    out_ += ' ';
                    out_ += binary_symbols[static_cast<unsigned>(n.operation)];
                    out_ += ' ';
                    append(n.right);
                } else if constexpr (std::same_as<T, unary>) {
                    out_ += unary_symbols[static_cast<unsigned>(n.operation)];
                    append(n.operand);
                } else {
                    append(n.operand);
                    if constexpr (std::same_as<T, null_test>) {
                        out_ += n.negated ? " IS NOT NULL" : " IS NULL";
                    } else if constexpr (std::same_as<T, between>) {
                        out_ += n.negated ? " NOT BETWEEN " : " BETWEEN ";
                        append(n.lower);
                        out_ += " AND ";
                        append(n.upper);
                    } else if constexpr (std::same_as<T, in>) {
                        out_ += n.negated ? " NOT IN " : " IN ";
                        list(n.values);
                    }
                }
                out_ += ')';
            }
        });
    }

public:
    explicit printer(cursor input) : input_(input) {}

    std::string run()
    {
        if (!input_.tree.empty()) append(input_.tree.root());
        return std::move(out_);
    }
};

} // namespace detail

[[nodiscard]] inline std::string format(tree_view tree)
{
    return detail::printer({tree}).run();
}

[[nodiscard]] inline std::string format(const parse_error& error)
{
    std::string result = error.message + " at byte " + std::to_string(error.source.offset);
    if (!error.expected.empty()) result += ", expected " + error.expected;
    if (!error.actual.empty()) result += ", found " + error.actual;
    return result;
}

[[nodiscard]] inline std::string format(const semantic_error& error)
{
    return error.message + " at byte " + std::to_string(error.source.offset);
}

[[nodiscard]] inline std::string format(const comparison_report& report)
{
    if (report.equivalent()) return "equivalent";
    std::string text = report.indeterminate() ? "indeterminate" : "different";
    for (const auto& item : report.differences) {
        text += "\nroot";
        for (auto position : item.path) text += "[" + std::to_string(position) + "]";
        switch (item.kind) {
        case difference_kind::node_kind_mismatch: text += " node kind"; break;
        case difference_kind::operator_mismatch: text += " operator"; break;
        case difference_kind::column_mismatch: text += " column"; break;
        case difference_kind::literal_kind_mismatch: text += " literal kind"; break;
        case difference_kind::literal_value_mismatch: text += " literal"; break;
        case difference_kind::function_mismatch: text += " function"; break;
        case difference_kind::argument_count_mismatch: text += " argument count or shape"; break;
        case difference_kind::cast_mismatch: text += " cast"; break;
        case difference_kind::type_mismatch: text += " type or nullability"; break;
        case difference_kind::unsupported_equivalence: text += " incomplete or incompatible resolution"; break;
        }
        text += ", expected " + item.expected + ", found " + item.actual;
    }
    return text;
}

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_FORMAT_H
