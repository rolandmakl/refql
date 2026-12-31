find_package(SQLite3 3.37 REQUIRED)

add_library(refql_sqlite
    connection.cpp
    configuration.cpp
    maintenance.cpp
    storage.cpp
    hooks.cpp
    functions.cpp
    extensions.cpp
    statement.cpp
    row_view.cpp
    transaction.cpp
    integrity.cpp
    error.cpp
    mapping.cpp
    crud.cpp
    rowid.cpp
    query.cpp
    expression.cpp
    aggregate.cpp
)
add_library(refql::sqlite ALIAS refql_sqlite)
set_target_properties(refql_sqlite PROPERTIES OUTPUT_NAME refql-sqlite)
target_include_directories(refql_sqlite PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>")
target_compile_features(refql_sqlite PUBLIC cxx_std_20)
refql_use_cxx20(refql_sqlite)
target_compile_options(refql_sqlite PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(refql_sqlite PUBLIC SQLite::SQLite3)

# Some distributions omit these entry points even when sqlite3.h declares them.
include(CheckCXXSymbolExists)
include(CMakePushCheckState)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_LIBRARIES SQLite::SQLite3)
foreach(symbol IN ITEMS serialize deserialize compileoption_get create_module_v2 load_extension)
    string(TOUPPER "${symbol}" feature)
    check_cxx_symbol_exists(sqlite3_${symbol} sqlite3.h REFQL_HAVE_${feature})
    if(REFQL_HAVE_${feature})
        target_compile_definitions(refql_sqlite PRIVATE REFQL_HAVE_${feature})
    endif()
endforeach()
cmake_pop_check_state()
