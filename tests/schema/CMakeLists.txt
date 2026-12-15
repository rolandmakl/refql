foreach(test IN ITEMS schema foreign_key validation)
    add_executable(sqlite_${test} ${test}.cpp)
    target_link_libraries(sqlite_${test} PRIVATE refql::sqlite_mapping)
    target_compile_options(sqlite_${test} PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME sqlite.${test} COMMAND sqlite_${test})
endforeach()

add_test(NAME sqlite.schema_invalid COMMAND ${CMAKE_COMMAND}
    -DCXX=${CMAKE_CXX_COMPILER} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include
    -P ${CMAKE_CURRENT_SOURCE_DIR}/invalid.cmake)
