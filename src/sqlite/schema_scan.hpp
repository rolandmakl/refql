#ifndef REFQL_SQLITE_SCHEMA_SCAN_H
#define REFQL_SQLITE_SCHEMA_SCAN_H

#include <refql/sqlite/parser.hpp>
#include <refql/sql/ast/detail/names.hpp>
#include <refql/inspection.hpp>

namespace refql::sqlite::detail {

// SQLite catalogs expose key positions and storage flags, but the original
// DDL owns CHECKs, expression keys and partial predicates. Only split at
// structural delimiters. Comments, strings and quoted names are one token.
class schema_scan
{
    using kind = sql::ast::detail::token_kind;
    std::string_view input_;
    std::vector<sql::ast::detail::token> tokens_;
    std::optional<sql::ast::parse_error> error_;

    auto word(std::size_t i) const
    {
        auto r = tokens_[i].source;
        return input_.substr(r.offset, r.length);
    }

    auto parse(std::size_t begin, std::size_t end) const
    {
        auto start = tokens_[begin].source.offset;
        return parse_expression(input_.substr(start, tokens_[end].source.offset - start));
    }

public:
    explicit schema_scan(std::string_view input) : input_(input)
    {
        namespace ast = sql::ast;
        constexpr ast::parse_limits limits;
        if (input.size() > limits.max_input_bytes) {
            error_ = ast::detail::diagnostic(input, {}, ast::parse_error_kind::input_limit_exceeded, "DDL too large");
            return;
        }
        auto rules = expression_rules;
        rules.scan_ddl = true;
        ast::detail::lexer lex(input, rules, limits.max_tokens);
        for (;;) {
            auto next = lex.next();
            if (!next) {
                error_ = std::move(next.error());
                return;
            }
            tokens_.push_back(*next);
            if (next->kind == kind::end_of_input) return;
        }
    }

    std::vector<inspected_check> checks() const
    {
        using sql::ast::detail::word_is;
        std::vector<inspected_check> result;
        if (error_) {
            result.push_back({{}, unexpected(*error_)});
            return result;
        }
        std::size_t depth = 0, begin = 0;
        std::optional<std::string> name;
        for (std::size_t i = 0; i + 1 < tokens_.size(); ++i) {
            if (tokens_[i].kind == kind::left) {
                if (depth == 1 && word_is(word(i-1), "CHECK")) {
                    begin = i + 1;
                    if (i >= 3 && word_is(word(i-3), "CONSTRAINT"))
                        name = sql::ast::detail::unquote(word(i-2));
                }
                ++depth;
            } else if (tokens_[i].kind == kind::right && depth && --depth == 1 && begin) {
                result.push_back({std::move(name), parse(begin, i)});
                name.reset();
                begin = 0;
            }
        }
        return result;
    }

    void index(inspected_index& item) const
    {
        using sql::ast::detail::word_is;
        if (error_) {
            for (auto& key : item.terms)
                if (!key.column) key.expression.emplace(unexpected(*error_));
            if (item.partial) item.predicate.emplace(unexpected(*error_));
            return;
        }
        std::size_t depth = 0, begin = 0, position = 0;
        for (std::size_t i = 0; i + 1 < tokens_.size(); ++i) {
            auto token = tokens_[i].kind;
            if (token == kind::left) {
                if (!depth++) begin = i + 1;
            } else if ((token == kind::comma && depth == 1) || (token == kind::right && depth && --depth == 0)) {
                if (position == item.terms.size() || i <= begin) break;
                auto& term = item.terms[position++];
                if (!term.column) {
                    auto end = i - (word_is(word(i-1), "DESC") || word_is(word(i-1), "ASC"));
                    term.expression = parse(begin, end);
                }
                begin = i + 1;
                if (!depth) {
                    if (item.partial && word_is(word(begin), "WHERE"))
                        item.predicate = parse(begin + 1, tokens_.size()-1);
                    item.supported &= position == item.terms.size();
                    return;
                }
            }
        }
        item.supported = false;
    }
};

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_SCHEMA_SCAN_H
