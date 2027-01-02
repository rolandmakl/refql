#ifndef REFQL_SQL_BUILDER_H
#define REFQL_SQL_BUILDER_H

#include <charconv>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace refql::sql {

// Only use syntax available in the linked SQLite library. The default
// keeps the original json_type/json_extract implementation.
enum class sqlite_json_support : unsigned char { legacy, arrow, binary };

// Private statement-local storage. Only append trusted syntax, generated
// numbers and quoted identifiers. Application values travel through bindings.
class builder
{
    std::string text_;

public:
    std::size_t scope = 0;
    bool conflict = false;

    sqlite_json_support json_support;

    explicit builder(std::size_t estimate, sqlite_json_support support = {})
        : json_support(support) { text_.reserve(estimate); }

    builder& append(std::string_view text)
    {
        text_ += text;
        return *this;
    }

    builder& identifier(std::string_view name)
    {
        text_ += '"';
        for (;;) {
            auto pos = name.find('"');
            if (pos == name.npos)
                break;
            text_ += name.substr(0, pos + 1);
            text_ += '"';
            name.remove_prefix(pos + 1);
        }
        text_ += name;
        text_ += '"';
        return *this;
    }

    builder& number(std::size_t value)
    {
        char digits[std::numeric_limits<std::size_t>::digits10 + 1];
        auto end = std::to_chars(digits, digits + sizeof digits, value).ptr;
        text_.append(digits, end);
        return *this;
    }

    builder& parameter(char prefix, std::size_t slot)
    {
        text_ += prefix;
        return number(slot);
    }

    std::size_t size() const { return text_.size(); }
    std::string_view slice(std::size_t start, std::size_t length) const
    { return std::string_view(text_).substr(start, length); }
    void truncate(std::size_t size) { text_.resize(size); }
    std::string take_suffix(std::size_t start)
    {
        auto result = text_.substr(start);
        text_.resize(start);
        return result;
    }

    [[nodiscard]] std::string finish() && { return std::move(text_); }
};

} // namespace refql::sql

#endif // REFQL_SQL_BUILDER_H
