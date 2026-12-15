cmake_minimum_required(VERSION 3.22)
project(refql LANGUAGES CXX)

add_subdirectory(src/sqlite)

add_library(refql_reflection INTERFACE)
add_library(refql::reflection ALIAS refql_reflection)
target_include_directories(refql_reflection INTERFACE ${PROJECT_SOURCE_DIR}/include)
target_compile_features(refql_reflection INTERFACE cxx_std_26)
target_compile_options(refql_reflection INTERFACE -freflection)

add_library(refql_sqlite_mapping STATIC EXCLUDE_FROM_ALL src/sqlite/validation.cpp)
target_compile_options(refql_sqlite_mapping PRIVATE -Wall -Wextra -Wpedantic)
add_library(refql::sqlite_mapping ALIAS refql_sqlite_mapping)
target_link_libraries(refql_sqlite_mapping PUBLIC refql::reflection refql::sqlite)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests/cpp)
    add_subdirectory(tests/sqlite)
    add_subdirectory(tests/mapping)
    add_subdirectory(tests/schema)
endif()
