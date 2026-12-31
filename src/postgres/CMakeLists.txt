add_library(refql_postgres
        driver.cpp
        connection_factory.cpp
        types.cpp
        objects.cpp
        locks.cpp
        large_object.cpp
        settings.cpp
        diagnostics.cpp
        cancellation.cpp
        notifications.cpp
        explain.cpp
        execution.cpp
        transport.cpp
        pipeline.cpp
        copy.cpp
        crud.cpp
        query.cpp
        expression.cpp
        aggregate.cpp
)
add_library(refql::postgres ALIAS refql_postgres)
set_target_properties(refql_postgres PROPERTIES OUTPUT_NAME refql-postgres)
target_compile_features(refql_postgres PUBLIC cxx_std_20)
refql_use_cxx20(refql_postgres)
target_include_directories(refql_postgres PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>")
target_compile_options(refql_postgres PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(refql_postgres PRIVATE PostgreSQL::PostgreSQL)

if(NOT REFQL_BUILD_MAPPING)
    return()
endif()

add_library(refql_postgres_mapping EXCLUDE_FROM_ALL schema.cpp validation.cpp inspection.cpp)
target_compile_options(refql_postgres_mapping PRIVATE -Wall -Wextra -Wpedantic)
add_library(refql::postgres_mapping ALIAS refql_postgres_mapping)
target_link_libraries(refql_postgres_mapping PUBLIC refql::refql refql::postgres)
