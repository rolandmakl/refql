add_library(crud_test_backend STATIC memory.cpp)
target_compile_features(crud_test_backend PRIVATE cxx_std_23)
target_include_directories(crud_test_backend PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(crud_test_backend PRIVATE -Wall -Wextra -Wpedantic)

add_executable(crud_dispatch dispatch.cpp)
target_link_libraries(crud_dispatch PRIVATE refql::refql crud_test_backend)
target_compile_options(crud_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME crud.dispatch COMMAND crud_dispatch)

if(NOT REFQL_BUILD_SQLITE)
    return()
endif()

add_executable(sqlite_crud crud.cpp)
target_link_libraries(sqlite_crud PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_crud PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.crud COMMAND sqlite_crud)

add_executable(sqlite_shared_crud shared_crud.cpp)
target_link_libraries(sqlite_shared_crud PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_shared_crud PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.shared_crud COMMAND sqlite_shared_crud)

add_executable(sqlite_bulk bulk.cpp)
target_link_libraries(sqlite_bulk PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_bulk PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.bulk COMMAND sqlite_bulk)

add_executable(sqlite_changes changes.cpp)
target_link_libraries(sqlite_changes PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_changes PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.changes COMMAND sqlite_changes)

add_executable(sqlite_mutation mutation.cpp)
target_link_libraries(sqlite_mutation PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_mutation PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.mutation COMMAND sqlite_mutation)

add_executable(sqlite_rowid rowid.cpp)
target_link_libraries(sqlite_rowid PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_rowid PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.rowid COMMAND sqlite_rowid)

add_test(NAME sqlite.rowid_invalid COMMAND ${CMAKE_COMMAND}
    -DCXX=${CMAKE_CXX_COMPILER} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include
    -P ${CMAKE_CURRENT_SOURCE_DIR}/invalid_rowid.cmake)
