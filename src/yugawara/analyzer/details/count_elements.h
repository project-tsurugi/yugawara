#pragma once

#include <cstddef>

#include <takatori/relation/graph.h>
#include <takatori/scalar/expression.h>

namespace yugawara::analyzer::details {

/**
 * @brief the number of elements in the intermediate plan.
 * @details This only supports the elements which may appear before the optimization.
 */
struct element_count {
    /// @brief the number of relational operators.
    std::size_t operators {};
    /// @brief the total number of relational operators, their columns, and scalar expressions.
    std::size_t elements {};
};

/**
 * @brief counts the elements in the scalar expression.
 * @param expression the target expression
 * @return the number of elements, including the ones in the nested scalar subqueries
 */
[[nodiscard]] element_count count_elements(::takatori::scalar::expression const& expression);

/**
 * @brief counts the elements in the query graph.
 * @param graph the target graph
 * @return the number of elements, including the ones in the nested subqueries.
 *      If relation subqueries share a query graph, it is counted for each of them, as if they were already expanded.
 *      The numbers are saturated if they are extremely large.
 */
[[nodiscard]] element_count count_elements(::takatori::relation::graph_type const& graph);

} // namespace yugawara::analyzer::details
