foreach(test IN ITEMS schema foreign_key validation maintenance)
    add_executable(sqlite_${test} ${test}.cpp)
    target_link_libraries(sqlite_${test} PRIVATE refql::sqlite_mapping)
    target_compile_options(sqlite_${test} PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME sqlite.${test} COMMAND sqlite_${test})
endforeach()

add_test(NAME sqlite.schema_invalid COMMAND ${CMAKE_COMMAND}
    -DCXX=${CMAKE_CXX_COMPILER} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include
    -P ${CMAKE_CURRENT_SOURCE_DIR}/invalid.cmake)

add_executable(schema_dispatch dispatch.cpp)
target_link_libraries(schema_dispatch PRIVATE refql::refql)
target_compile_options(schema_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME schema.dispatch COMMAND schema_dispatch)

add_executable(maintenance_example ${PROJECT_SOURCE_DIR}/examples/maintenance/main.cpp)
target_link_libraries(maintenance_example PRIVATE refql::sqlite_mapping)
target_compile_options(maintenance_example PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME schema.maintenance_example COMMAND maintenance_example)
