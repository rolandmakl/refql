#pragma once

#include <expected>
#include <string>

namespace refql {

struct error
{
    int code;
    int extended_code;
    std::string message;
    std::string operation;
    std::string sqlstate{};
};

template<class T>
using result = std::expected<T, error>;

} // namespace refql
