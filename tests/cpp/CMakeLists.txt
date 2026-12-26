foreach(probe IN ITEMS field_visitor annotations define_aggregate expected)
    add_executable(${probe} ${probe}.cpp)
    target_compile_options(${probe} PRIVATE -std=c++26 -Wall -Wextra -Wpedantic)
    add_test(NAME ${probe} COMMAND ${probe})
endforeach()
target_compile_options(field_visitor PRIVATE -freflection)
target_compile_options(annotations PRIVATE -freflection)
target_compile_options(define_aggregate PRIVATE -freflection)

add_executable(generator generator.cpp)
target_compile_options(generator PRIVATE -std=c++23 -Wall -Wextra -Wpedantic)
add_test(NAME generator COMMAND generator)

foreach(standard IN ITEMS 17 23)
    set(probe branch_hints_${standard})
    add_executable(${probe} branch_hints.cpp)
    target_include_directories(${probe} PRIVATE ${PROJECT_SOURCE_DIR}/include)
    target_compile_options(${probe} PRIVATE -std=c++${standard} -Wall -Wextra -Wpedantic)
    add_test(NAME ${probe} COMMAND ${probe})
endforeach()

add_executable(policy policy.cpp)
target_compile_features(policy PRIVATE cxx_std_23)
target_include_directories(policy PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_options(policy PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME policy COMMAND policy)

add_test(NAME policy.invalid COMMAND ${CMAKE_COMMAND}
    -DCXX=${CMAKE_CXX_COMPILER} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include
    -P ${CMAKE_CURRENT_SOURCE_DIR}/invalid_policy.cmake)
