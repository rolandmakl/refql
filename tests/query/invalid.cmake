execute_process(
    COMMAND "${CXX}" -std=c++26 -freflection -fsyntax-only -fno-diagnostics-show-caret "-I${INCLUDE_DIR}"
            "${CMAKE_CURRENT_LIST_DIR}/invalid.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
if(status EQUAL 0)
    message(FATAL_ERROR "Invalid queries compiled successfully")
endif()
foreach(example IN ITEMS transient_member wrong_operand foreign_predicate foreign_sort nonnullable_member
        dynamic_foreign_predicate dynamic_foreign_order dynamic_wrong_operand incompatible_list nullable_list
        empty_projection duplicate_projection foreign_projection mismatched_type missing_field
        transient_projection duplicated_name nullable_to_required required_to_nullable ambiguous_projection
        runtime_foreign_projection runtime_foreign_collection unchecked_projection
        foreign_row_member transient_row_member foreign_row_selector temporary_row_view)
    if(NOT diagnostics MATCHES "${example}\\(\\)")
        message(FATAL_ERROR "Missing diagnostic for '${example}'\n${diagnostics}")
    endif()
endforeach()
