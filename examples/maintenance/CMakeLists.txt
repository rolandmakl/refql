cmake_minimum_required(VERSION 3.22)
project(refql_maintenance_example LANGUAGES CXX)

set(BUILD_TESTING OFF)
add_subdirectory(../.. refql EXCLUDE_FROM_ALL)
add_executable(maintenance main.cpp)
target_link_libraries(maintenance PRIVATE refql::sqlite_mapping)
