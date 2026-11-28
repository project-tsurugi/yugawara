#include "row_prefix_requirement.h"

#include <takatori/relation/intermediate/limit.h>

#include <takatori/util/downcast.h>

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
    };
}

} // namespace

std::optional<row_prefix_requirement> find_row_prefix_requirement(relation::expression const& expr) {
    if (expr.kind() == relation::intermediate::limit::tag) {
        return find_limit_requirement(unsafe_downcast<relation::intermediate::limit>(expr));
    }
    return {};
}

} // namespace yugawara::analyzer::details
