#pragma once

#include <vector>

#include <takatori/relation/graph.h>
#include <takatori/relation/details/mapping_element.h>
#include <takatori/plan/graph.h>

#include "exchange_column_info_map.h"
#include "stream_variable_rewriter_context.h"

namespace yugawara::analyzer::details {

/**
 * @brief rewrites all stream variables in the given step plan.
 * @details This also removes unused stream variables and exchange columns.
 *      This accepts `escape` operators in process steps, but they will be removed in this operation.
 * @param exchange_map
 * @param graph
 * @pre exchange_column_collector
 */
void rewrite_stream_variables(
        exchange_column_info_map& exchange_map,
        ::takatori::plan::graph_type& graph);

/**
 * @brief rewrites all stream variables in the given query graph, and the references to them in the given mappings.
 * @details Each stream variable declared in the graph is replaced with a new individual one, or removed if it is unused.
 *      The query graphs of scalar subqueries and predicates (e.g. `EXISTS`) in the graph are also rewritten.
 *      On the other hand, the query graphs of relation subqueries in the graph are left untouched:
 *      only the destinations of their mappings are rewritten.
 * @param graph the target query graph
 * @param mappings the mappings from the output columns of the graph:
 *      their sources are rewritten, and their destinations are left untouched
 * @throws std::domain_error if the graph or the mappings refer to stream variables which the graph does not declare
 */
void rewrite_stream_variables(
        ::takatori::relation::graph_type& graph,
        std::vector<::takatori::relation::details::mapping_element>& mappings);

/**
 * @brief rewrites all stream variables in the given query graph.
 * @details Each stream variable declared in the graph is replaced with a new individual one, or removed if it is unused.
 *      The query graphs of scalar subqueries and predicates (e.g. `EXISTS`) in the graph are also rewritten.
 *      On the other hand, the query graphs of relation subqueries in the graph are left untouched:
 *      only the destinations of their mappings are rewritten.
 * @param context the context for stream variable rewriting, which will be updated by this operation
 * @param graph the target query graph
 */
void rewrite_stream_variables(
        stream_variable_rewriter_context& context,
        ::takatori::relation::graph_type& graph);

} // namespace yugawara::analyzer::details
