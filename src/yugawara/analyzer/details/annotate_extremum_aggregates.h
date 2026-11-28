#pragma once

#include <takatori/relation/graph.h>

#include "path_capability.h"

namespace yugawara::analyzer::details {

/**
 * @brief adds the MIN/MAX optimization hints to the aggregate functions (see binding::aggregate_function_info::extremum_kind).
 * @details This only annotates the `aggregate` operators which satisfy all of the following:
 *
 *      - it has no group keys (that is, it aggregates the whole input relation)
 *      - it has exactly one aggregate function with exactly one argument, and the function is the well-known
 *        `MIN` or `MAX` (see binding::aggregate_function_info::well_known_kind)
 *      - its input comes from a `scan` through the operators which preserve the row order
 *        (see find_ordered_source()), and the argument is a column of the `scan`
 *      - for `MIN`, the column is not nullable
 *
 *      The annotated function is replaced with a new descriptor, so that the other descriptors which share the
 *      original function information are never affected.
 *      This never changes the plan itself: the hints are used by the succeeding optimizations,
 *      and they never appear in the serialized plans.
 * @param graph the target graph
 * @param capability_options the options to find the path capabilities (see find_path_capabilities())
 * @see rewrite_scan()
 */
void annotate_extremum_aggregates(
        ::takatori::relation::graph_type& graph,
        path_capability_options const& capability_options);

} // namespace yugawara::analyzer::details
