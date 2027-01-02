add_executable(query_expressions expressions.cpp)
target_link_libraries(query_expressions PRIVATE refql::refql)
target_compile_options(query_expressions PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.expressions COMMAND query_expressions)

add_library(query_test_backend STATIC range.cpp)
refql_use_cxx20(query_test_backend)
target_include_directories(query_test_backend PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(query_test_backend PRIVATE -Wall -Wextra -Wpedantic)

add_executable(query_dispatch dispatch.cpp)
target_link_libraries(query_dispatch PRIVATE refql::refql query_test_backend)
target_compile_options(query_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.dispatch COMMAND query_dispatch)

add_test(NAME query.invalid COMMAND ${CMAKE_COMMAND}
    -DCXX=${CMAKE_CXX_COMPILER} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include
    -P ${CMAKE_CURRENT_SOURCE_DIR}/invalid.cmake)

add_library(stream_test_backend STATIC sequence.cpp)
refql_use_cxx20(stream_test_backend)
target_include_directories(stream_test_backend PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(stream_test_backend PRIVATE -Wall -Wextra -Wpedantic)

add_executable(streaming_dispatch streaming_dispatch.cpp)
target_link_libraries(streaming_dispatch PRIVATE refql::refql stream_test_backend)
target_compile_options(streaming_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.streaming_dispatch COMMAND streaming_dispatch)

add_executable(sql_builder sql_builder.cpp)
refql_use_cxx20(sql_builder)
target_include_directories(sql_builder PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(sql_builder PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.sql_builder COMMAND sql_builder)

foreach(backend IN ITEMS sqlite postgres)
    if(TARGET refql::${backend}_mapping)
        find_package(Threads REQUIRED)
        foreach(suite IN ITEMS async_mapping pmr_mapping relationships relationship_predicates arithmetic scalar reductions expression_writes expression_modes upsert defaults constraints temporal temporal_modes decimal decimal_modes json)
            set(target ${backend}_${suite})
            add_executable(${target} ${suite}.cpp)
            target_compile_definitions(${target} PRIVATE DB_${backend})
            target_link_libraries(${target} PRIVATE refql::${backend}_mapping Threads::Threads)
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
            add_test(NAME ${backend}.${suite} COMMAND ${target})
            set_tests_properties(${backend}.${suite} PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
        endforeach()
    endif()
endforeach()

if(NOT REFQL_BUILD_SQLITE)
    return()
endif()

add_executable(sqlite_query execution.cpp)
target_link_libraries(sqlite_query PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_query PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.query COMMAND sqlite_query)

add_executable(sqlite_dynamic_query dynamic.cpp)
target_link_libraries(sqlite_dynamic_query PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_dynamic_query PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.dynamic_query COMMAND sqlite_dynamic_query)

add_executable(sqlite_projection projection.cpp)
target_link_libraries(sqlite_projection PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_projection PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.projection COMMAND sqlite_projection)

add_executable(sqlite_dynamic_projection dynamic_projection.cpp)
target_link_libraries(sqlite_dynamic_projection PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_dynamic_projection PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.dynamic_projection COMMAND sqlite_dynamic_projection)

add_executable(sqlite_batch batch.cpp)
target_link_libraries(sqlite_batch PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_batch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.batch COMMAND sqlite_batch)

add_executable(sqlite_streaming streaming.cpp)
target_link_libraries(sqlite_streaming PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_streaming PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.streaming COMMAND sqlite_streaming)

add_executable(sqlite_sources sources.cpp)
target_link_libraries(sqlite_sources PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_sources PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.sources COMMAND sqlite_sources)

add_executable(sqlite_joins joins.cpp)
target_link_libraries(sqlite_joins PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_joins PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.joins COMMAND sqlite_joins)

add_executable(sqlite_joined_queries joined_queries.cpp)
target_link_libraries(sqlite_joined_queries PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_joined_queries PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.joined_queries COMMAND sqlite_joined_queries)

add_executable(sqlite_aggregates aggregates.cpp)
target_link_libraries(sqlite_aggregates PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_aggregates PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.aggregates COMMAND sqlite_aggregates)

add_executable(sqlite_grouping grouping.cpp)
target_link_libraries(sqlite_grouping PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_grouping PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.grouping COMMAND sqlite_grouping)

add_executable(sqlite_dynamic_grouping dynamic_grouping.cpp)
target_link_libraries(sqlite_dynamic_grouping PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_dynamic_grouping PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.dynamic_grouping COMMAND sqlite_dynamic_grouping)

add_executable(sqlite_shared_query shared_query.cpp)
target_link_libraries(sqlite_shared_query PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_shared_query PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.shared_query COMMAND sqlite_shared_query)

add_executable(sqlite_shared_streaming shared_streaming.cpp)
target_link_libraries(sqlite_shared_streaming PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_shared_streaming PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.shared_streaming COMMAND sqlite_shared_streaming)

add_executable(sqlite_shared_grouping shared_grouping.cpp)
target_link_libraries(sqlite_shared_grouping PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_shared_grouping PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.shared_grouping COMMAND sqlite_shared_grouping)

add_executable(sqlite_prepared prepared.cpp)
target_link_libraries(sqlite_prepared PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_prepared PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.prepared COMMAND sqlite_prepared)

add_executable(sqlite_views views.cpp)
target_link_libraries(sqlite_views PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_views PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.views COMMAND sqlite_views)

add_executable(sqlite_keyset keyset.cpp)
target_link_libraries(sqlite_keyset PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_keyset PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.keyset COMMAND sqlite_keyset)

add_executable(sqlite_relational relational.cpp)
target_link_libraries(sqlite_relational PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_relational PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.relational COMMAND sqlite_relational)

add_executable(sqlite_composite composite.cpp)
target_link_libraries(sqlite_composite PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_composite PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.composite COMMAND sqlite_composite)

add_executable(sqlite_analytics analytics.cpp)
target_link_libraries(sqlite_analytics PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_analytics PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.analytics COMMAND sqlite_analytics)
