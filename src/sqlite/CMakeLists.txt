find_package(SQLite3 3.37 REQUIRED)

add_library(refql_sqlite
    connection.cpp
    statement.cpp
    row_view.cpp
    transaction.cpp
    integrity.cpp
    error.cpp
    mapping.cpp
    crud.cpp
    rowid.cpp
    query.cpp
    aggregate.cpp
)
add_library(refql::sqlite ALIAS refql_sqlite)
set_target_properties(refql_sqlite PROPERTIES OUTPUT_NAME refql-sqlite)
target_include_directories(refql_sqlite PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>")
target_compile_features(refql_sqlite PUBLIC cxx_std_23)
target_compile_options(refql_sqlite PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(refql_sqlite PUBLIC SQLite::SQLite3)
