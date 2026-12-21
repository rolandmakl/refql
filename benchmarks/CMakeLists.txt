find_package(benchmark 1.9 CONFIG REQUIRED)

function(refql_benchmarks backend)
    add_executable(bench_${backend} main.cpp)
    target_include_directories(bench_${backend} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/${backend})
    target_link_libraries(bench_${backend} PRIVATE refql::${backend}_mapping benchmark::benchmark)
    target_compile_options(bench_${backend} PRIVATE -Wall -Wextra -Wpedantic)
    if(backend STREQUAL postgres)
        target_compile_definitions(bench_postgres PRIVATE REFQL_BENCH_PIPELINE)
        target_link_libraries(bench_postgres PRIVATE PostgreSQL::PostgreSQL)
    elseif(backend STREQUAL sqlite)
        target_compile_definitions(bench_sqlite PRIVATE REFQL_BENCH_ROWID)
    endif()

    if(BUILD_TESTING AND backend STREQUAL sqlite)
        add_test(NAME benchmark.smoke COMMAND bench_sqlite memory
            "--benchmark_filter=/reuse|^application/" --benchmark_min_time=1x)
    endif()

    # Each probe is a standalone consumer. Build only on request, with the
    # library already built, so its sources never contribute to probe timing.
    foreach(kind IN ITEMS driver metadata mapping crud typed dynamic grouped)
        set(widths 5 20 100)
        if(kind STREQUAL driver)
            set(widths 0)
        endif()
        foreach(width IN LISTS widths)
            set(name probe_${backend}_${kind}_${width})
            add_executable(${name} EXCLUDE_FROM_ALL compile/main.cpp compile/probe.cpp)
            target_compile_definitions(${name} PRIVATE PROBE_${kind} WIDTH=${width} DB_${backend})
            if(kind STREQUAL driver)
                target_link_libraries(${name} PRIVATE refql::${backend})
            else()
                target_link_libraries(${name} PRIVATE refql::${backend}_mapping)
            endif()
        endforeach()
    endforeach()
endfunction()

if(REFQL_BUILD_SQLITE)
    refql_benchmarks(sqlite)
endif()
if(REFQL_BUILD_POSTGRES)
    refql_benchmarks(postgres)

    # This sweep varies the entire fixture, independently of the standard suite.
    add_executable(bench_postgres_lookup EXCLUDE_FROM_ALL postgres/lookups.cpp)
    target_link_libraries(bench_postgres_lookup PRIVATE
        refql::postgres_mapping benchmark::benchmark PostgreSQL::PostgreSQL)
    target_compile_options(bench_postgres_lookup PRIVATE -Wall -Wextra -Wpedantic)
endif()
