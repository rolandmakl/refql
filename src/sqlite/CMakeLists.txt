find_package(SQLite3 REQUIRED)

add_library(refql_sqlite
    connection.cpp
    statement.cpp
    row_view.cpp
    transaction.cpp
    error.cpp
    mapping.cpp
)
add_library(refql::sqlite ALIAS refql_sqlite)
target_include_directories(refql_sqlite PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_features(refql_sqlite PUBLIC cxx_std_23)
target_compile_options(refql_sqlite PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(refql_sqlite PUBLIC SQLite::SQLite3)
