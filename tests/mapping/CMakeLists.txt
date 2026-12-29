add_executable(record_reflection reflection.cpp)
target_link_libraries(record_reflection PRIVATE refql::reflection)
target_compile_options(record_reflection PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME reflection.record COMMAND record_reflection)

add_executable(pmr_reflection pmr.cpp)
target_link_libraries(pmr_reflection PRIVATE refql::reflection)
target_compile_options(pmr_reflection PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME reflection.pmr COMMAND pmr_reflection)

if(NOT REFQL_BUILD_SQLITE)
    return()
endif()

add_executable(sqlite_mapping record.cpp)
target_link_libraries(sqlite_mapping PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_mapping PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.mapping COMMAND sqlite_mapping)

add_executable(sqlite_shared_mapping shared.cpp)
target_link_libraries(sqlite_shared_mapping PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_shared_mapping PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.shared_mapping COMMAND sqlite_shared_mapping)
