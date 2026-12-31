#ifndef REFQL_SQL_AST_DETAIL_NAMES_H
#define REFQL_SQL_AST_DETAIL_NAMES_H

#include <refql/sql/ast/detail/lexer.hpp>

namespace refql::sql::ast::detail {

constexpr std::string unquote(std::string_view word)
{
    if (word.size() < 2 || (word.front() != '"' && word.front() != '\'' &&
                            word.front() != '\x60' && word.front() != '['))
        return std::string(word);
    char delimiter = word.back();
    word.remove_prefix(1);
    word.remove_suffix(1);
    std::string result;
    for (std::size_t i = 0; i < word.size(); ++i) {
        result.push_back(word[i]);
        if (word[i] == delimiter && i + 1 < word.size() && word[i+1] == delimiter) ++i;
    }
    return result;
}

} // namespace refql::sql::ast::detail

#endif // REFQL_SQL_AST_DETAIL_NAMES_H
