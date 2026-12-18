add_executable(sqlite_crud crud.cpp)
target_link_libraries(sqlite_crud PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_crud PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.crud COMMAND sqlite_crud)

add_library(crud_test_backend STATIC memory.cpp)
target_compile_features(crud_test_backend PRIVATE cxx_std_23)
target_include_directories(crud_test_backend PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(crud_test_backend PRIVATE -Wall -Wextra -Wpedantic)

add_executable(crud_dispatch dispatch.cpp)
target_link_libraries(crud_dispatch PRIVATE refql::refql crud_test_backend)
target_compile_options(crud_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME crud.dispatch COMMAND crud_dispatch)

add_executable(crud_example ${PROJECT_SOURCE_DIR}/examples/basic/main.cpp)
target_link_libraries(crud_example PRIVATE refql::sqlite_mapping)
target_compile_options(crud_example PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME crud.example COMMAND crud_example)

add_executable(sqlite_shared_crud shared_crud.cpp)
target_link_libraries(sqlite_shared_crud PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_shared_crud PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.shared_crud COMMAND sqlite_shared_crud)
