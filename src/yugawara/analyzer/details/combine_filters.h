#pragma once

#include <takatori/relation/graph.h>

namespace yugawara::analyzer::details {

/**
 * @brief combines the adjacent `filter` operators into one.
 * @details The conditions are connected by balanced `AND` operators, from the upstream to the downstream.
 *      This assumes that the runtime evaluates the conjunction in `filter` from left to right, and stops
 *      at the first term which is not `TRUE` (that is, `FALSE` or `NULL`).
 * @param graph the target graph
 */
void combine_filters(::takatori::relation::graph_type& graph);

} // namespace yugawara::analyzer::details
