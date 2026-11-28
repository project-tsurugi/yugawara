#include "row_prefix_requirement.h"

#include <takatori/relation/sort_direction.h>
#include <takatori/relation/intermediate/aggregate.h>
#include <takatori/relation/intermediate/limit.h>

#include <takatori/util/downcast.h>

#include <yugawara/binding/aggregate_function_info.h>

namespace yugawara::analyzer::details {

namespace relation = ::takatori::relation;

using ::takatori::util::unsafe_downcast;

namespace {

std::optional<row_prefix_requirement> find_limit_requirement(relation::intermediate::limit const& expr) {
    if (expr.sort_keys().empty() || !expr.group_keys().empty()) {
        return {};
    }
    auto&& slice = expr.row_slice();
    // FIXME: currently we do not consider the limit with the effective start position (other than immediate `0`)
    if (auto&& start = slice.start(); !start.is_absent()) {
        if (auto position = start.immediate_if(); !position || *position != 0) {
            return {};
        }
    }
    std::optional<std::size_t> count {};
    // NOTE: the limit with the variable count may not stop early (it can be NULL)
    if (auto value = slice.count().immediate_if()) {
        count.emplace(*value);
    }
    return row_prefix_requirement {
            expr.sort_keys(),
            !slice.count().is_absent(),
            count,
            false,
    };
}

std::optional<row_prefix_requirement> find_aggregate_requirement(relation::intermediate::aggregate const& expr) {
    if (!expr.group_keys().empty() || expr.columns().size() != 1) {
        return {};
    }
    auto&& column = expr.columns().front();
    if (column.arguments().size() != 1) {
        return {};
    }
    auto order = binding::unwrap(column.function()).early_stop_order();
    if (!order) {
        return {};
    }
    // NOTE: the function result is the argument of the first input row (see early_stop_order())
    return row_prefix_requirement {
            { { column.arguments().front(), *order } },
            true,
            1,
            true,
    };
}

} // namespace

std::optional<row_prefix_requirement> find_row_prefix_requirement(relation::expression const& expr) {
    switch (expr.kind()) {
        case relation::intermediate::limit::tag:
            return find_limit_requirement(unsafe_downcast<relation::intermediate::limit>(expr));
        case relation::intermediate::aggregate::tag:
            return find_aggregate_requirement(unsafe_downcast<relation::intermediate::aggregate>(expr));
        default:
            return {};
    }
}

} // namespace yugawara::analyzer::details
