#pragma once

#include <takatori/relation/graph.h>

namespace yugawara::analyzer::details {

/**
 * @brief adds the MIN/MAX optimization hints to the aggregate functions (see binding::aggregate_function_info::early_stop_order()).
 * @details This only annotates the `aggregate` operators which satisfy all of the following:
 *
 *      - it has no group keys (that is, it aggregates the whole input relation)
 *      - it has exactly one aggregate function with exactly one argument, and the function is the well-known
 *        `MIN` or `MAX` (see binding::aggregate_function_info::well_known_kind)
 *      - for `MIN`, the argument never becomes null, that is, it comes from a table column which is not nullable,
 *        through the operators which pass the variable as is, and never from the side of outer joins which may be
 *        padded with nulls, or a `filter` on the way removes the rows whose argument is null
 *        (e.g. `c > 0`, `c LIKE '...'`, or `c IS NOT NULL` in the conjunctive condition)
 *
 *      This never checks whether or not the input rows can be provided in the order of the argument:
 *      the succeeding optimizations decide it.
 *      The annotated function is replaced with a new descriptor, so that the other descriptors which share the
 *      original function information are never affected.
 *      This never changes the plan itself: the hints are used by the succeeding optimizations,
 *      and they never appear in the serialized plans.
 * @param graph the target graph
 * @see rewrite_scan()
 */
void annotate_extremum_aggregates(::takatori::relation::graph_type& graph);

} // namespace yugawara::analyzer::details
