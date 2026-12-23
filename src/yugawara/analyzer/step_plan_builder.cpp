#include <yugawara/analyzer/step_plan_builder.h>

#include <takatori/relation/graph.h>

#include <takatori/plan/graph.h>

#include "details/collect_process_steps.h"
#include "details/collect_exchange_steps.h"
#include "details/collect_step_relations.h"

#include "details/collect_exchange_columns.h"
#include "details/rewrite_stream_variables.h"
#include "details/validate_step_plan_size.h"

namespace yugawara::analyzer {

namespace relation = ::takatori::relation;
namespace plan = ::takatori::plan;

step_plan_builder::step_plan_builder(options_type options) noexcept
    : options_(std::move(options))
{}

step_plan_builder::options_type& step_plan_builder::options() noexcept {
    return options_;
}

step_plan_builder::options_type const& step_plan_builder::options() const noexcept {
    return options_;
}

plan::graph_type step_plan_builder::operator()(relation::graph_type&& graph) const {
    ::takatori::plan::graph_type result {};

    // collect exchange steps and rewrite to step plan operators
    details::collect_exchange_steps(graph, result, options_);

    // collect process steps
    details::collect_process_steps(std::move(graph), result);

    // connect between processes and exchanges
    details::collect_step_relations(result);

    // NOTE: must be before fixing columns, which takes time in proportion to (the number of steps) x (columns)
    details::validate_step_plan_size(options_.query_size_limits(), result);

    // fix exchange columns
    auto exchange_map = details::collect_exchange_columns(
            result,
            options_.query_size_limits().max_total_exchange_column_count());

    // rewrite all stream variables, and remove redundant columns
    details::rewrite_stream_variables(exchange_map, result);

    return result;
}

} // namespace yugawara::analyzer
