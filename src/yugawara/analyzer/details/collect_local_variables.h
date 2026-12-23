#pragma once

#include <optional>

#include <cstddef>

#include <takatori/scalar/expression.h>

#include <takatori/relation/graph.h>

#include <takatori/util/ownership_reference.h>

namespace yugawara::analyzer::details {

/**
 * @brief collects local variable declarations and process them.
 * @param graph the target graph
 * @param always_inline whether to inline all local variables
 * @param max_growth the maximum total number of scalar expressions to be added by inlining,
 *      or empty if it is not limited
 * @throws query_size_limit_error if the expressions grow too much
 */
void collect_local_variables(
        ::takatori::relation::graph_type& graph,
        bool always_inline = false,
        std::optional<std::size_t> max_growth = {});

/**
 * @brief collects local variable declarations and process them.
 * @param expression the target expression
 * @param always_inline whether to inline all local variables
 * @param max_growth the maximum total number of scalar expressions to be added by inlining,
 *      or empty if it is not limited
 * @throws query_size_limit_error if the expressions grow too much
 */
void collect_local_variables(
        ::takatori::util::ownership_reference<::takatori::scalar::expression> expression,
        bool always_inline = false,
        std::optional<std::size_t> max_growth = {});

} // namespace yugawara::analyzer::details
