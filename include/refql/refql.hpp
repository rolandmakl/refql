#pragma once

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
