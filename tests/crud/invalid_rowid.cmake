execute_process(
    COMMAND "${CXX}" -std=c++26 -freflection -fsyntax-only -fno-diagnostics-show-caret
            -Wno-unused-result "-I${INCLUDE_DIR}" "${CMAKE_CURRENT_LIST_DIR}/invalid_rowid.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
if(status EQUAL 0)
    message(FATAL_ERROR "Unsupported rowid insert policies compiled successfully")
endif()
foreach(example IN ITEMS supplied_keys prepared_supplied count_only unsupported_modifier)
    if(NOT diagnostics MATCHES "${example}\\(")
        message(FATAL_ERROR "Missing diagnostic for '${example}'\n${diagnostics}")
    endif()
endforeach()
