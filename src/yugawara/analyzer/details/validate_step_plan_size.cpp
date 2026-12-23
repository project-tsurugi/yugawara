#include "validate_step_plan_size.h"

#include <string_view>

#include <cstddef>

#include <takatori/plan/process.h>
#include <takatori/relation/graph.h>
#include <takatori/util/downcast.h>
#include <takatori/util/exception.h>
#include <takatori/util/string_builder.h>

#include "query_size_limit_error.h"

namespace yugawara::analyzer::details {

namespace plan = ::takatori::plan;
namespace relation = ::takatori::relation;

using ::takatori::util::string_builder;
using ::takatori::util::throw_exception;
using ::takatori::util::unsafe_downcast;

namespace {

[[noreturn]] void raise(
        std::string_view title,
        std::size_t value,
        std::size_t limit,
        ::takatori::document::region const& region = {}) {
    throw_exception(query_size_limit_error {
            string_builder {}
                    << "the execution plan is too large: the number of " << title << " is " << value
                    << ", but it must be less than or equal to " << limit
                    << string_builder::to_string,
            region,
    });
}

// NOTE: the order of operators in the graph is not stable
[[nodiscard]] ::takatori::document::region first_region(relation::graph_type const& operators) {
    ::takatori::document::region result {};
    for (auto&& expr : operators) {
        if (auto region = expr.region(); region && (!result || region.first() < result.first())) {
            result = region;
        }
    }
    return result;
}

} // namespace

void validate_step_plan_size(query_size_limits const& limits, plan::graph_type const& plan) {
    if (auto&& limit = limits.max_step_count(); limit && plan.size() > *limit) {
        raise("steps", plan.size(), *limit);
    }
    for (auto&& step : plan) {
        if (step.kind() != plan::step_kind::process) {
            continue;
        }
        auto&& operators = unsafe_downcast<plan::process>(step).operators();
        if (auto&& limit = limits.max_process_operator_count(); limit && operators.size() > *limit) {
            raise("operators in a process", operators.size(), *limit, first_region(operators));
        }
    }
}

} // namespace yugawara::analyzer::details
