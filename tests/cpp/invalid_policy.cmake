execute_process(
    COMMAND "${CXX}" -std=c++23 -fsyntax-only -fno-diagnostics-show-caret "-I${INCLUDE_DIR}"
            "${CMAKE_CURRENT_LIST_DIR}/invalid_policy.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
if(status EQUAL 0)
    message(FATAL_ERROR "Conflicting policies compiled successfully")
endif()
foreach(example IN ITEMS duplicate_setting conflicting_strategies invalid_set)
    if(NOT diagnostics MATCHES "${example}\\(\\)")
        message(FATAL_ERROR "Missing diagnostic for '${example}'\n${diagnostics}")
    endif()
endforeach()
