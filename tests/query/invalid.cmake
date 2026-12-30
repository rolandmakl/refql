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
        foreign_row_member transient_row_member foreign_row_selector temporary_row_view
        non_relationship foreign_source_member transient_source_member wrong_role_filter
        wrong_role_sort wrong_role_projection mixed_roles duplicate_scoped_column dynamic_role_filter
        dynamic_role_list dynamic_role_sort dynamic_role_projection scoped_dynamic_mismatch
        implicit_role_loss invalid_scoped_operand ambiguous_source_member
        join_without_fk join_wrong_target join_duplicate join_unrelated join_foreign_key_role
        join_ambiguous_relationship join_ambiguous_reverse join_bad_parent join_ambiguous_predicate
        join_ambiguous_projection join_ambiguous_order join_duplicate_column join_outside_projection
        join_nested_foreign_role join_required_null join_inner_null join_dynamic_loss join_implicit_named
        join_single_source_null mapping_missing mapping_duplicate mapping_transient mapping_wrong_owner
        mapping_required_null mapping_optional_required mapping_wrong_type mapping_outside resolve_outside
        ambiguous_join_list joined_wrong_operand joined_ambiguous_runtime mismatched_dynamic_sort
        mismatched_dynamic_column mismatched_dynamic_filter ambiguous_get wrong_role_get mismatched_dynamic_get
        sum_string avg_boolean min_blob max_boolean count_predicate nested_aggregate aggregate_in_where
        aggregate_wrong_source aggregate_wrong_role aggregate_ambiguous duplicate_aggregate duplicate_count
        aggregate_with_bare_field aggregate_with_bare_sort mapped_mixed_aggregate mapped_narrow_count
        mapped_missing_optional mapped_narrow_sum
        empty_group duplicate_key aggregate_key outside_key ambiguous_key bare_projection bare_named
        implicit_grouped_record bare_order previous_bare_order wrong_aggregate_order bare_having
        wrong_aggregate_having wrong_count_operand null_count comparison_in_where
        dynamic_aggregate_where aggregate_order_without_keys having_without_keys
        foreign_group_key different_group_scope mismatched_group_order mismatched_group_predicate
        runtime_group_wrong_type runtime_group_foreign_field runtime_group_foreign_aggregate
        runtime_group_duplicate_aggregate runtime_group_bare_suffix runtime_group_implicit_record
        static_group_dynamic_keys foreign_related_count invalid_relationship_threshold
        wrong_nested_source wrong_nested_domain fractional_remainder unsigned_negation foreign_runtime_number
        incompatible_coalesce incompatible_case invalid_text_function invalid_numeric_cast
        foreign_scalar_filter foreign_scalar_order
        foreign_computed_key computed_group_bare_field computed_where_aggregate filtered_wrong_source
        nested_computed_aggregate filtered_distinct_window computed_window_wrong_source
        foreign_assignment_expression nullable_assignment_expression wrong_assignment_domain
        aggregate_returning window_returning foreign_returning_expression
        wrong_correlation_domain foreign_in_expression
        excluded_select excluded_update excluded_returning excluded_insert excluded_target
        nullable_upsert foreign_upsert wrong_upsert_type upsert_primary_key)
    if(NOT diagnostics MATCHES "${example}\\(\\)")
        message(FATAL_ERROR "Missing diagnostic for '${example}'\n${diagnostics}")
    endif()
endforeach()

foreach(reason IN ITEMS "relationship does not start at this root" "ambiguous junction direction"
        "a relationship test accepts filters" "a relationship test cannot order"
        "junction endpoints must be distinct" "incompatible relationship projection")
    if(NOT diagnostics MATCHES "${reason}")
        message(FATAL_ERROR "Missing relationship diagnostic for '${reason}'")
    endif()
endforeach()
