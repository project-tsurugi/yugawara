#pragma once

#include <takatori/plan/graph.h>

#include <yugawara/query_size_limits.h>

namespace yugawara::analyzer::details {

/**
 * @brief validates the number of steps and operators in each process.
 * @details This is available even if the columns of exchanges are not yet fixed.
 * @param limits the limits
 * @param plan the target step plan
 * @throws query_size_limit_error if the plan exceeds the limits
 */
void validate_step_plan_size(query_size_limits const& limits, ::takatori::plan::graph_type const& plan);

} // namespace yugawara::analyzer::details
