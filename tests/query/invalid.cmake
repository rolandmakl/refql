execute_process(
    COMMAND "${CXX}" -std=c++26 -freflection -fsyntax-only -fno-diagnostics-show-caret "-I${INCLUDE_DIR}"
            "${CMAKE_CURRENT_LIST_DIR}/invalid.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
if(status EQUAL 0)
    message(FATAL_ERROR "Invalid queries compiled successfully")
endif()
foreach(example IN ITEMS transient_member wrong_operand foreign_predicate foreign_sort nonnullable_member
        dynamic_foreign_predicate dynamic_foreign_order dynamic_wrong_operand incompatible_list nullable_list)
    if(NOT diagnostics MATCHES "${example}\\(\\)")
        message(FATAL_ERROR "Missing diagnostic for '${example}'\n${diagnostics}")
    endif()
endforeach()
