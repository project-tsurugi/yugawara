#pragma once

#include <takatori/relation/graph.h>

namespace yugawara::analyzer::details {

/**
 * @brief removes all optimizer hints from the operators in the graph.
 * @param graph the target graph
 */
void remove_optimizer_hints(::takatori::relation::graph_type& graph);

} // namespace yugawara::analyzer::details
