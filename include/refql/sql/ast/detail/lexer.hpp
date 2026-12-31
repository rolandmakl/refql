#ifndef REFQL_SQL_AST_DETAIL_LEXER_H
#define REFQL_SQL_AST_DETAIL_LEXER_H

#include <refql/sql/ast/diagnostic.hpp>

namespace refql::sql::ast::detail {

// Only the public backend entry points choose the syntax accepted by a
// connection-free parse. Binding powers increase with operator precedence.
struct syntax
{
    bool scan_ddl = false;
    bool nested_comments = false;
    bool cr_ends_comment = true;
    bool alternative_quotes = false;
    bool hex_blobs = false;
    bool double_equal = false;
    bool double_colon = false;
    bool empty_in = false;
    bool chained_comparisons = false;
    int is_power = 35;
    int relational_power = 40;
    int membership_power = 45;
    int concat_power = 50;
    int complement_power = 51;
};

enum class token_kind
{
    end_of_input, identifier, integer, real, string, blob, left, right, comma,
    plus, minus, star, slash, percent, tilde, concat, equal, unequal,
    less, less_equal, greater, greater_equal, double_colon,
    null_, true_, false_, current_date, current_time, current_timestamp,
    and_, or_, not_, is_, between_, in_, cast_, as_, case_, when_, then_, else_, end_,
    unsupported
};

struct token
{
    token_kind kind = token_kind::end_of_input;
    source_range source{};
};

constexpr bool digit(char c) { return c >= '0' && c <= '9'; }
constexpr char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
constexpr bool letter(char c)
{
    return (upper(c) >= 'A' && upper(c) <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 128;
}
constexpr bool word_is(std::string_view word, std::string_view keyword)
{
    if (word.size() != keyword.size()) return false;
    for (std::size_t i = 0; i < word.size(); ++i)
        if (upper(word[i]) != keyword[i]) return false;
    return true;
}

constexpr token_kind keyword(std::string_view word)
{
    using enum token_kind;
    struct entry { std::string_view text; token_kind kind; };
    constexpr entry words[]{
        {"NULL", null_}, {"TRUE", true_}, {"FALSE", false_}, {"CURRENT_DATE", current_date},
        {"CURRENT_TIME", current_time}, {"CURRENT_TIMESTAMP", current_timestamp},
        {"AND", and_}, {"OR", or_}, {"NOT", not_}, {"IS", is_}, {"BETWEEN", between_},
        {"IN", in_}, {"CAST", cast_}, {"AS", as_}, {"CASE", case_}, {"WHEN", when_},
        {"THEN", then_}, {"ELSE", else_}, {"END", end_},
        {"SELECT", unsupported}, {"EXISTS", unsupported}, {"DISTINCT", unsupported},
        {"FROM", unsupported}, {"WHERE", unsupported}, {"OVER", unsupported},
        {"COLLATE", unsupported}, {"DEFAULT", unsupported}, {"LIKE", unsupported}
    };
    for (auto [text, kind] : words)
        if (word_is(word, text)) return kind;
    return identifier;
}

constexpr parse_error diagnostic(std::string_view input, source_range range, parse_error_kind kind,
                                 std::string_view message, std::string_view expected = {})
{
    // Keep diagnostics bounded even when the offending token spans the input.
    return {kind, range, std::string(message), std::string(expected),
            std::string(input.substr(range.offset, std::min<std::size_t>(range.length, 80)))};
}

class lexer
{
    using result_type = refql::expected<token, parse_error>;
    std::string_view input_;
    const syntax& syntax_;
    std::size_t remaining_;
    std::uint32_t pos_ = 0;
    std::uint32_t start_ = 0;

    constexpr char peek(std::size_t distance = 0) const
    {
        return distance < input_.size() - pos_ ? input_[pos_ + distance] : '\0';
    }

    constexpr bool take(char c)
    {
        if (peek() != c) return false;
        ++pos_;
        return true;
    }

    constexpr source_range range() const { return {start_, pos_ - start_}; }
    constexpr token emit(token_kind kind) const { return {kind, range()}; }
    constexpr result_type fail(parse_error_kind kind, std::string_view message) const
    {
        return refql::unexpected(diagnostic(input_, range(), kind, message));
    }

    constexpr result_type quoted(char delimiter)
    {
        while (pos_ < input_.size()) {
            if (input_[pos_++] != delimiter) continue;
            if (delimiter != ']' && take(delimiter)) continue;
            return emit(delimiter == '\'' ? token_kind::string : token_kind::identifier);
        }
        if (delimiter == '\'')
            return fail(parse_error_kind::unterminated_string, "unterminated string literal");
        return fail(parse_error_kind::unterminated_identifier, "unterminated quoted identifier");
    }

    constexpr result_type blob()
    {
        ++pos_; // Opening quote after X.
        auto first = pos_;
        while (digit(peek()) || (upper(peek()) >= 'A' && upper(peek()) <= 'F')) ++pos_;
        if ((pos_ - first) % 2 || !take('\''))
            return fail(parse_error_kind::invalid_blob, "expected pairs of hexadecimal digits");
        return emit(token_kind::blob);
    }

    constexpr result_type number()
    {
        while (digit(peek())) ++pos_;
        bool real = take('.');
        if (real)
            while (digit(peek())) ++pos_;
        if (take('e') || take('E')) {
            real = true;
            if (!take('+')) take('-');
            if (!digit(peek()))
                return fail(parse_error_kind::invalid_number, "missing exponent digits");
            while (digit(peek())) ++pos_;
        }
        if (letter(peek()) || peek() == '.')
            return fail(parse_error_kind::invalid_number, "invalid numeric literal");
        return emit(real ? token_kind::real : token_kind::integer);
    }

public:
    constexpr lexer(std::string_view input, const syntax& engine, std::size_t max_tokens)
        : input_(input), syntax_(engine), remaining_(max_tokens) {}

    constexpr result_type next()
    {
        using enum token_kind;
        for (;;) {
            while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r' || peek() == '\f')
                ++pos_;
            start_ = pos_;
            if (pos_ == input_.size()) return emit(end_of_input);
            if (peek() == '-' && peek(1) == '-') {
                pos_ += 2;
                while (pos_ < input_.size() && peek() != '\n'
                       && (!syntax_.cr_ends_comment || peek() != '\r')) ++pos_;
            } else if (peek() == '/' && peek(1) == '*') {
                pos_ += 2;
                unsigned depth = 1;
                while (depth) {
                    if (pos_ == input_.size())
                        return fail(parse_error_kind::unterminated_comment, "unterminated block comment");
                    char c = input_[pos_++];
                    if (c == '*' && take('/')) --depth;
                    else if (syntax_.nested_comments && c == '/' && take('*')) ++depth;
                }
            } else break;
        }
        if (!remaining_)
            return fail(parse_error_kind::token_limit_exceeded, "SQL token limit exceeded");
        --remaining_;
        // DDL extraction only needs balanced delimiters, words and quotes.
        // Leave unrelated numeric formats and extension operators opaque.
        if (syntax_.scan_ddl && digit(peek())) {
            ++pos_;
            return emit(unsupported);
        }
        if (digit(peek()) || (peek() == '.' && digit(peek(1)))) return number();

        char c = input_[pos_++];
        if (letter(c)) {
            if (!syntax_.scan_ddl && syntax_.hex_blobs && upper(c) == 'X' && peek() == '\'') return this->blob();
            while (letter(peek()) || digit(peek()) || peek() == '$') ++pos_;
            return emit(keyword(input_.substr(start_, pos_ - start_)));
        }
        switch (c) {
        case '\'': case '"': return quoted(c);
        case '[': case '\x60':
            if (syntax_.alternative_quotes) return quoted(c == '[' ? ']' : c);
            break;
        case '(': return emit(left);
        case ')': return emit(right);
        case ',': return emit(comma);
        case '+': return emit(plus);
        case '-': return emit(minus);
        case '*': return emit(star);
        case '/': return emit(slash);
        case '%': return emit(percent);
        case '~': return emit(tilde);
        case '=':
            if (syntax_.double_equal) take('=');
            return emit(equal);
        case '<':
            if (take('>')) return emit(unequal);
            return emit(take('=') ? less_equal : less);
        case '>': return emit(take('=') ? greater_equal : greater);
        case '!': if (take('=')) return emit(unequal); break;
        case '|': if (take('|')) return emit(concat); break;
        case ':': if (syntax_.double_colon && take(':')) return emit(double_colon); break;
        case '?': case '$': case '@': case ';': return emit(unsupported);
        }
        if (syntax_.scan_ddl) return emit(unsupported);
        return fail(parse_error_kind::unexpected_character, "unexpected character in SQL expression");
    }
};

} // namespace refql::sql::ast::detail

#endif // REFQL_SQL_AST_DETAIL_LEXER_H
