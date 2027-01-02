add_library(yugawara

    # root
    yugawara/compiler.cpp
    yugawara/compiler_options.cpp
    yugawara/compiled_info.cpp
    yugawara/compiler_result.cpp
    yugawara/details/collect_restricted_features.cpp

    # remote execution
    yugawara/remote/location_info.cpp
    yugawara/remote/location_object_scanner.cpp
    yugawara/remote/location_options.cpp
    yugawara/remote/details/element_location.cpp
    yugawara/remote/details/compute_operation_locations.cpp
    yugawara/remote/details/decide_operator_locations.cpp

    # storage information
    yugawara/storage/relation.cpp
    yugawara/storage/table.cpp
    yugawara/storage/column.cpp
    yugawara/storage/column_value.cpp
    yugawara/storage/index.cpp
    yugawara/storage/partition_key_element.cpp
    yugawara/storage/partition/prefix_extractor.cpp
    yugawara/storage/partition/character_prefix.cpp
    yugawara/storage/partition/binary_prefix.cpp
    yugawara/storage/partition/floor_division.cpp
    yugawara/storage/partition/floor_fractional.cpp
    yugawara/storage/partition/date_truncate.cpp
    yugawara/storage/partition/timestamp_truncate.cpp
    yugawara/storage/sequence.cpp
    yugawara/storage/provider.cpp
    yugawara/storage/basic_prototype_processor.cpp
    yugawara/storage/details/index_key_element.cpp
    yugawara/storage/details/search_key_element.cpp
    yugawara/storage/details/configurable_provider_base.cpp

    yugawara/storage/resolve_prototype.cpp

    # type system
    yugawara/type/category.cpp
    yugawara/type/comparable.cpp
    yugawara/type/conversion.cpp
    yugawara/type/repository.cpp

    # function information
    yugawara/function/declaration.cpp

    # aggregate function information
    yugawara/aggregate/declaration.cpp

    # descriptor entities
    yugawara/binding/relation_info.cpp
    yugawara/binding/exchange_info.cpp
    yugawara/binding/index_info.cpp
    yugawara/binding/external_relation_info.cpp
    yugawara/binding/variable_info.cpp
    yugawara/binding/table_column_info.cpp
    yugawara/binding/external_variable_info.cpp
    yugawara/binding/function_info.cpp
    yugawara/binding/aggregate_function_info.cpp
    yugawara/binding/schema_info.cpp
    yugawara/binding/table_info.cpp
    yugawara/binding/extract.cpp
    yugawara/binding/factory.cpp
    yugawara/binding/aggregate_function_utils.cpp

    # variable binding
    yugawara/variable/declaration.cpp
    yugawara/variable/criteria.cpp
    yugawara/variable/predicate.cpp
    yugawara/variable/comparison.cpp
    yugawara/variable/negation.cpp
    yugawara/variable/quantification.cpp

    # schema
    yugawara/schema/declaration.cpp
    yugawara/schema/catalog.cpp
    yugawara/schema/search_path.cpp

    # extensions
    yugawara/extension/scalar/aggregate_function_call.cpp
    yugawara/extension/scalar/subquery.cpp
    yugawara/extension/scalar/exists.cpp
    yugawara/extension/scalar/quantified_compare.cpp
    yugawara/extension/relation/subquery.cpp
    yugawara/extension/relation/fence.cpp

    # analyzer
    yugawara/analyzer/expression_mapping.cpp
    yugawara/analyzer/expression_resolution.cpp
    yugawara/analyzer/variable_mapping.cpp
    yugawara/analyzer/variable_resolution.cpp
    yugawara/analyzer/expression_analyzer.cpp
    yugawara/analyzer/balanced_binary.cpp
    yugawara/analyzer/block.cpp
    yugawara/analyzer/block_algorithm.cpp
    yugawara/analyzer/block_builder.cpp
    yugawara/analyzer/variable_liveness_info.cpp
    yugawara/analyzer/variable_liveness_analyzer.cpp

    # planner
    yugawara/analyzer/step_plan_builder.cpp
    yugawara/analyzer/join_strategy.cpp
    yugawara/analyzer/join_info.cpp
    yugawara/analyzer/aggregate_strategy.cpp
    yugawara/analyzer/aggregate_info.cpp
    yugawara/analyzer/details/block_expression_util.cpp
    yugawara/analyzer/details/step_plan_builder_options.cpp
    yugawara/analyzer/details/collect_process_steps.cpp
    yugawara/analyzer/details/collect_exchange_steps.cpp
    yugawara/analyzer/details/never_interferes_with_reader.cpp
    yugawara/analyzer/details/collect_step_relations.cpp
    yugawara/analyzer/details/stream_variable_rewriter_context.cpp
    yugawara/analyzer/details/exchange_column_info.cpp
    yugawara/analyzer/details/exchange_column_info_map.cpp
    yugawara/analyzer/details/collect_exchange_columns.cpp
    yugawara/analyzer/details/scalar_expression_variable_rewriter.cpp
    yugawara/analyzer/details/rewrite_stream_variables.cpp
    yugawara/analyzer/details/remove_variable_aliases.cpp
    yugawara/analyzer/details/remove_optimizer_hints.cpp
    yugawara/analyzer/details/remove_redundant_sort_keys.cpp

    # normalizer
    yugawara/analyzer/intermediate_plan_normalizer.cpp
    yugawara/analyzer/details/expand_subquery.cpp
    yugawara/analyzer/details/insert_fences.cpp
    yugawara/analyzer/details/rewrite_correlated_subquery.cpp

    # optimizer
    yugawara/analyzer/intermediate_plan_optimizer.cpp
    yugawara/analyzer/index_selection_parameters.cpp
    yugawara/analyzer/parametric_index_estimator.cpp
    yugawara/analyzer/details/boolean_constants.cpp
    yugawara/analyzer/details/intermediate_plan_optimizer_options.cpp
    yugawara/analyzer/details/decompose_projections.cpp
    yugawara/analyzer/details/remove_unused_stream_variables.cpp
    yugawara/analyzer/details/stream_variable_availability.cpp
    yugawara/analyzer/details/stream_variable_flow_info.cpp
    yugawara/analyzer/details/stream_variable_flow_info_entry.cpp
    yugawara/analyzer/details/decompose_predicate.cpp
    yugawara/analyzer/details/collect_stream_variables.cpp
    yugawara/analyzer/details/push_down_filters.cpp
    yugawara/analyzer/details/pull_up_fence.cpp
    yugawara/analyzer/details/push_down_limits.cpp
    yugawara/analyzer/details/row_slice_utils.cpp
    yugawara/analyzer/details/path_capability.cpp
    yugawara/analyzer/details/ordered_relation.cpp
    yugawara/analyzer/details/absorb_limits.cpp
    yugawara/analyzer/details/annotate_extremum_aggregates.cpp
    yugawara/analyzer/details/row_prefix_requirement.cpp
    yugawara/analyzer/details/simplify_predicate.cpp
    yugawara/analyzer/details/remove_redundant_conditions.cpp
    yugawara/analyzer/details/index_estimator_result.cpp
    yugawara/analyzer/details/search_key_term.cpp
    yugawara/analyzer/details/search_key_term_builder.cpp
    yugawara/analyzer/details/search_key_type_checker.cpp
    yugawara/analyzer/details/scan_key_collector.cpp
    yugawara/analyzer/details/index_candidate.cpp
    yugawara/analyzer/details/rewrite_join.cpp
    yugawara/analyzer/details/collect_join_keys.cpp
    yugawara/analyzer/details/rewrite_scan.cpp
    yugawara/analyzer/details/classify_expression.cpp
    yugawara/analyzer/details/inline_variables.cpp
    yugawara/analyzer/details/collect_local_variables.cpp
    yugawara/analyzer/details/remove_orphaned_elements.cpp
    yugawara/analyzer/details/decompose_prefix_match.cpp
    yugawara/analyzer/details/decompose_filter.cpp
    yugawara/analyzer/details/combine_filters.cpp
    yugawara/analyzer/details/count_elements.cpp
    yugawara/analyzer/details/validate_step_plan_size.cpp
    yugawara/analyzer/details/compare_value.cpp
    yugawara/analyzer/details/range_hint.cpp
    yugawara/analyzer/details/decompose_disjunction_range.cpp

    # analyzer misc.
    yugawara/analyzer/details/detect_join_endpoint_style.cpp

    # serializer
    yugawara/serializer/object_scanner.cpp
    yugawara/serializer/details/binding_scanner.cpp
    yugawara/serializer/details/resolution_scanner.cpp
    yugawara/serializer/details/predicate_scanner.cpp
    yugawara/serializer/details/extension_type_property_scanner.cpp
    yugawara/serializer/details/extension_scalar_property_scanner.cpp
    yugawara/serializer/details/extension_relation_property_scanner.cpp
    yugawara/serializer/utils.cpp

    # utilities
    yugawara/util/sharded_shared_mutex.cpp
)

target_include_directories(yugawara
    PRIVATE .
)

target_link_libraries(yugawara
    PUBLIC yugawara-api
    PUBLIC takatori
    PRIVATE tsl::hopscotch_map
    PRIVATE glog::glog
)

set_target_properties(yugawara
    PROPERTIES
        INSTALL_RPATH "\$ORIGIN"
)

install(
    TARGETS
        yugawara
    EXPORT
        ${export_name}
    LIBRARY
        DESTINATION ${CMAKE_INSTALL_LIBDIR}
        COMPONENT Runtime
    ARCHIVE
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/${export_name}
        COMPONENT Development
    RUNTIME
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT Runtime
)

# for tests
add_library(yugawara-impl INTERFACE)

target_include_directories(yugawara-impl
    INTERFACE .
)

target_link_libraries(yugawara-impl
    INTERFACE yugawara
    INTERFACE tsl::hopscotch_map
)
