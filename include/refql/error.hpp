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
};

template<class T>
using result = std::expected<T, error>;

} // namespace refql
