#include <yugawara/analyzer/intermediate_plan_optimizer.h>

#include <optional>
#include <utility>

#include "details/remove_optimizer_hints.h"
#include "details/remove_variable_aliases.h"
#include "details/remove_redundant_sort_keys.h"
#include "details/remove_unused_stream_variables.h"
#include "details/remove_redundant_conditions.h"
#include "details/push_down_filters.h"
#include "details/pull_up_fence.h"
#include "details/push_down_limits.h"
#include "details/flow_volume_info.h"
#include "details/rewrite_join.h"
#include "details/collect_join_keys.h"
#include "details/annotate_extremum_aggregates.h"
#include "details/rewrite_scan.h"
#include "details/collect_local_variables.h"
#include "details/decompose_prefix_match.h"
#include "details/decompose_filter.h"
#include "details/combine_filters.h"
#include "details/decompose_disjunction_range.h"
#include "details/absorb_limits.h"
#include "details/path_capability.h"

namespace yugawara::analyzer {

intermediate_plan_optimizer::intermediate_plan_optimizer(options_type options) noexcept
    : options_(std::move(options))
{}

intermediate_plan_optimizer::options_type& intermediate_plan_optimizer::options() noexcept {
    return options_;
}

intermediate_plan_optimizer::options_type const& intermediate_plan_optimizer::options() const noexcept {
    return options_;
}

static std::optional<remote::details::element_location> make_element_location(
        remote::location_options const& options) {
    if (!options.symbol_location_query()) {
        return {};
    }
    return remote::details::element_location { options };
}

static constexpr details::collect_join_keys_feature_set compute_join_keys_features(runtime_feature_set const& features) {
    details::collect_join_keys_feature_set results;
    results.insert(details::collect_join_keys_feature::cogroup);
    if (features.contains(runtime_feature::broadcast_exchange)) {
        results.insert(details::collect_join_keys_feature::broadcast_find);
        if (features.contains(runtime_feature::broadcast_join_scan)) {
            results.insert(details::collect_join_keys_feature::broadcast_scan);
        }
    }
    return results;
}

static constexpr details::scan_capability_options compute_scan_capabilities(runtime_feature_set const& features) {
    return details::scan_capability_options {
            features.contains(runtime_feature::backward_scan),
            features.contains(runtime_feature::scan_limit),
            features.contains(runtime_feature::ordered_scan),
            features.contains(runtime_feature::ordered_forward),
    };
}

void intermediate_plan_optimizer::operator()(::takatori::relation::graph_type& graph) {
    if (!options_.enable_optimizer_hints()) {
        details::remove_optimizer_hints(graph);
    }
    details::remove_variable_aliases(
            graph,
            options_.enable_external_variable_inlining());
    details::remove_redundant_sort_keys(graph);
    // details::decompose_projections(graph);
    details::remove_unused_stream_variables(graph);
    details::collect_local_variables(
            graph,
            options_.runtime_features().contains(runtime_feature::always_inline_scalar_local_variables),
            options_.max_expression_growth());
    details::decompose_prefix_match(graph);
    if (options_.enable_disjunction_range_hinting()) {
        details::decompose_filter(graph);
        details::decompose_disjunction_range(graph);
    }

    auto locations = make_element_location(options_.location_options());
    details::push_down_selections(graph, locations, options_.max_expression_growth());
    // NOTE: push_down_selections() may leave the filters whose condition is just `TRUE`,
    // and the succeeding passes like push_down_limits() treat them as the regular filters
    details::remove_redundant_conditions(graph);
    if (locations) {
        // NOTE: this must be after remove_redundant_conditions(),
        // not to take in the filters whose condition is just `TRUE`, together with the projects before them
        details::pull_up_fence(graph, *locations);
    }
    auto capability_options = details::make_path_capability_options(options_.runtime_features());
    details::push_down_limits(graph, options_.max_partial_limit_count(), capability_options);
    // FIXME: auto flow_volume = details::reorder_join(...);
    details::flow_volume_info flow_volume {};
    if (options_.runtime_features().contains(runtime_feature::index_join)) {
        details::rewrite_join(
                graph,
                options_.index_estimator(),
                options_.index_selection_parameters(),
                flow_volume,
                options_.runtime_features().contains(runtime_feature::index_join_scan),
                options_.search_key_restriction());
    }
    details::collect_join_keys(
            graph,
            flow_volume,
            compute_join_keys_features(options_.runtime_features()));
    details::annotate_extremum_aggregates(graph);
    details::rewrite_scan(
            graph,
            options_.index_estimator(),
            options_.index_selection_parameters(),
            compute_scan_capabilities(options_.runtime_features()),
            capability_options,
            options_.search_key_restriction());
    details::remove_redundant_conditions(graph);
    if (options_.runtime_features().contains(runtime_feature::scan_limit)) {
        details::absorb_limits(graph, capability_options);
    }
    // NOTE: must be the last, because the preceding passes assume that the conditions are decomposed
    if (options_.enable_filter_combining()) {
        details::combine_filters(graph);
    }
}

} // namespace yugawara::analyzer
