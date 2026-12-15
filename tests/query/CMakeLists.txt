add_executable(query_expressions expressions.cpp)
target_link_libraries(query_expressions PRIVATE refql::refql)
target_compile_options(query_expressions PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.expressions COMMAND query_expressions)

add_executable(sqlite_query execution.cpp)
target_link_libraries(sqlite_query PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_query PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.query COMMAND sqlite_query)

add_library(query_test_backend STATIC range.cpp)
target_compile_features(query_test_backend PRIVATE cxx_std_23)
target_include_directories(query_test_backend PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(query_test_backend PRIVATE -Wall -Wextra -Wpedantic)

add_executable(query_dispatch dispatch.cpp)
target_link_libraries(query_dispatch PRIVATE refql::refql query_test_backend)
target_compile_options(query_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.dispatch COMMAND query_dispatch)

add_test(NAME query.invalid COMMAND ${CMAKE_COMMAND}
    -DCXX=${CMAKE_CXX_COMPILER} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include
    -P ${CMAKE_CURRENT_SOURCE_DIR}/invalid.cmake)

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

add_executable(sqlite_streaming streaming.cpp)
target_link_libraries(sqlite_streaming PRIVATE refql::sqlite_mapping)
target_compile_options(sqlite_streaming PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME sqlite.streaming COMMAND sqlite_streaming)

add_library(stream_test_backend STATIC sequence.cpp)
target_compile_features(stream_test_backend PRIVATE cxx_std_23)
target_include_directories(stream_test_backend PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(stream_test_backend PRIVATE -Wall -Wextra -Wpedantic)

add_executable(streaming_dispatch streaming_dispatch.cpp)
target_link_libraries(streaming_dispatch PRIVATE refql::refql stream_test_backend)
target_compile_options(streaming_dispatch PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME query.streaming_dispatch COMMAND streaming_dispatch)
