#ifndef REFQL_REFQL_H
#define REFQL_REFQL_H

// Statement attributes, used after the condition: if (failed) REFQL_UNLIKELY ...
#if (defined(__GNUC__) || defined(__clang__)) && __cplusplus >= 202002L && defined(__has_cpp_attribute)
#  if __has_cpp_attribute(likely)
#    define REFQL_LIKELY [[likely]]
#  endif
#  if __has_cpp_attribute(unlikely)
#    define REFQL_UNLIKELY [[unlikely]]
#  endif
#endif

#ifndef REFQL_LIKELY
#  define REFQL_LIKELY
#endif
#ifndef REFQL_UNLIKELY
#  define REFQL_UNLIKELY
#endif

#define REFQL_COPY_PROTECTOR(Type)          \
    Type(const Type&) = delete;             \
    Type& operator=(const Type&) = delete

#define REFQL_MOVE_PROTECTOR(Type)          \
    Type(Type&&) = delete;                  \
    Type& operator=(Type&&) = delete

#define REFQL_COPY_DEFAULT(Type)            \
    Type(const Type&) = default;            \
    Type& operator=(const Type&) = default;

#define REFQL_MOVE_DEFAULT(Type)            \
    Type(Type&&) = default;                 \
    Type& operator=(Type&&) = default;

#endif // REFQL_REFQL_H
