execute_process(
    COMMAND "${CXX}" -std=c++26 -freflection -fsyntax-only -fno-diagnostics-show-caret "-I${INCLUDE_DIR}"
            "${CMAKE_CURRENT_LIST_DIR}/invalid.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
if(status EQUAL 0)
    message(FATAL_ERROR "Invalid schemas compiled successfully")
endif()
foreach(reason IN ITEMS
        "statement time is unavailable in schema expressions"
        "expected a row-local Boolean schema predicate"
        "expected a row-local index key"
        "expected a persisted field"
        "SQL view cannot declare a table or index"
        "SQL view cannot declare constraints or indexes"
        "choose either references or foreign_key"
        "a composite index needs at least two columns"
        "unknown composite index column"
        "unknown composite key column"
        "conflicting primary key declarations"
        "repeated composite key column"
        "duplicate unique constraint"
        "foreign key must target a complete primary or unique key"
        "expected persisted members of one target"
        "SET NULL or SET DEFAULT requires optional foreign keys"
        "repeated composite index column"
        "duplicate composite index"
        "composite index belongs on the record type"
        "incompatible foreign key types"
        "foreign key target must be primary or unique"
        "foreign key target is transient"
        "foreign key target must be a non-static data member"
        "SET NULL or SET DEFAULT requires an optional foreign key"
        "duplicate SQLite column name"
        "transient field cannot have column attributes"
        "primary key cannot be optional"
        "generated key requires std::int64_t"
        "conflicting key, default or generation policies"
        "default out of range"
        "text default requires a string"
        "incompatible clock default"
        "incompatible generated type"
        "nullable formula requires an optional column"
        "expected an unqualified column of the schema table"
        "not_null conflicts with std::optional"
        "multiple primary keys"
        "table annotation belongs on the record type"
        "repeated annotation"
        "an entity needs at least one persisted field"
        "annotation on a static data member"
        "SQLite reserves table names starting with sqlite_"
        "expected a nonempty identifier")
    if(NOT diagnostics MATCHES "refql: ${reason}")
        message(FATAL_ERROR "Missing diagnostic for '${reason}'\n${diagnostics}")
    endif()
endforeach()

# GCC can stop expanding the first formula after unrelated diagnostics.
execute_process(
    COMMAND "${CXX}" -std=c++26 -freflection -fsyntax-only -fno-diagnostics-show-caret "-I${INCLUDE_DIR}"
            "${CMAKE_CURRENT_LIST_DIR}/chained.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
if(status EQUAL 0 OR NOT diagnostics MATCHES "refql: generated columns cannot depend on generated columns")
    message(FATAL_ERROR "Missing diagnostic for chained generated columns\n${diagnostics}")
endif()

# Isolate constant evaluation from the intentionally ill-formed expressions above.
execute_process(
    COMMAND "${CXX}" -std=c++26 -freflection -fsyntax-only -fno-diagnostics-show-caret "-I${INCLUDE_DIR}"
            "${CMAKE_CURRENT_LIST_DIR}/duplicates.cpp"
    RESULT_VARIABLE status
    ERROR_VARIABLE diagnostics)
foreach(reason IN ITEMS "duplicate schema object name" "duplicate index term")
    if(status EQUAL 0 OR NOT diagnostics MATCHES "refql: ${reason}")
        message(FATAL_ERROR "Missing diagnostic for '${reason}'\n${diagnostics}")
    endif()
endforeach()
