#include "annotate_extremum_aggregates.h"

#include <cstdlib>
#include <memory>
#include <optional>

#include <takatori/relation/scan.h>
#include <takatori/relation/intermediate/aggregate.h>

#include <takatori/util/downcast.h>

#include <yugawara/binding/aggregate_function_info.h>

#include "ordered_relation.h"

namespace yugawara::analyzer::details {

namespace relation = ::takatori::relation;

using ::takatori::util::unsafe_downcast;

using extremum_kind = binding::aggregate_function_info::extremum_kind;

namespace {

std::optional<extremum_kind> find_extremum_kind(binding::aggregate_function_info const& info) {
    using well_known_kind = binding::aggregate_function_info::well_known_kind;
    auto well_known = info.well_known();
    if (!well_known) {
        return {};
    }
    switch (*well_known) {
        case well_known_kind::min: return extremum_kind::minimum;
        case well_known_kind::max: return extremum_kind::maximum;
    }
    std::abort();
}

void process(relation::intermediate::aggregate& expr, path_capability_options const& capability_options) {
    if (!expr.group_keys().empty() || expr.columns().size() != 1) {
        return;
    }
    auto&& column = expr.columns().front();
    if (column.arguments().size() != 1) {
        return;
    }
    auto&& info = binding::unwrap(column.function());
    if (info.extremum()) {
        return;
    }
    auto kind = find_extremum_kind(info);
    if (!kind) {
        return;
    }
    auto path = find_ordered_source(expr.input(), capability_options);
    if (!path.end || path.end->kind() != relation::scan::tag) {
        return;
    }
    auto&& scan = unsafe_downcast<relation::scan>(*path.end);
    auto source = find_source_column(scan, column.arguments().front());
    if (!source) {
        return;
    }
    // NOTE: nulls are the smallest values, so that the first row in ascending order may have null
    if (*kind == extremum_kind::minimum && source->criteria().nullity().nullable()) {
        return;
    }
    column.function() = binding::wrap(std::make_shared<binding::aggregate_function_info>(
            info.shared_declaration(),
            info.well_known(),
            kind));
}

} // namespace

void annotate_extremum_aggregates(
        relation::graph_type& graph,
        path_capability_options const& capability_options) {
    for (auto&& expr : graph) {
        if (expr.kind() == relation::intermediate::aggregate::tag) {
            process(unsafe_downcast<relation::intermediate::aggregate>(expr), capability_options);
        }
    }
}

} // namespace yugawara::analyzer::details
