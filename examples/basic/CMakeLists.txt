cmake_minimum_required(VERSION 3.22)
project(refql_example LANGUAGES CXX)

set(BUILD_TESTING OFF)
add_subdirectory(../.. refql EXCLUDE_FROM_ALL)
add_executable(basic main.cpp)
target_link_libraries(basic PRIVATE refql::sqlite_mapping)
