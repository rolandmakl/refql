cmake_minimum_required(VERSION 3.22)
project(refql LANGUAGES CXX)

add_subdirectory(src/sqlite)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests/cpp)
    add_subdirectory(tests/sqlite)
endif()
