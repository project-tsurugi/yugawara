#pragma once

#include <takatori/relation/graph.h>

#include <yugawara/analyzer/index_estimator.h>
#include <yugawara/analyzer/index_selection_parameters.h>
#include <yugawara/analyzer/search_key_restriction.h>

#include "flow_volume_info.h"

namespace yugawara::analyzer::details {

/**
 * @brief rewrites `join_relation` into `join_{scan,find} with suitable index.
 * @details This only rewrites `join_relation` without any key pairs nor endpoint conditions,
 *      and will retain `scan` with bounds or `find`.
 *      This never rewrite `join_relation` into `join_{scan,find}`.
 *      This also retains the join if the search keys of the best index do not depend on the opposite input,
 *      because it reads the same rows for each row of the opposite input.
 *      However, if such an index provides at most one row, this reads that input first and tries to use
 *      the best index of the opposite input.
 * @attention The graph must not contain the `filter` operators whose condition is just `TRUE`
 *      (see remove_redundant_conditions()), because this treats them as the regular `filter` operators,
 *      and then they prevent rewriting the joins which require their right input to be `scan` directly
 *      (e.g. left outer joins).
 * @param graph the target graph
 * @param index_estimator the index estimator
 * @param parameters the parameters to choose an index from the estimations
 * @param flow_volume the flow volume information
 * @param allow_join_scan whether to allow `join_scan` operations
 * @param restriction decides whether values must not be used as the search keys, or empty if there are no restrictions
 */
void rewrite_join(
        ::takatori::relation::graph_type& graph,
        analyzer::index_estimator const& index_estimator,
        index_selection_parameters const& parameters,
        flow_volume_info const& flow_volume,
        bool allow_join_scan = true,
        search_key_restriction const& restriction = {});

} // namespace yugawara::analyzer::details
