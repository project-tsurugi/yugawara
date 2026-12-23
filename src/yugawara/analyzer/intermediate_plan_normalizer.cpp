#include <yugawara/analyzer/intermediate_plan_normalizer.h>

#include <string_view>

#include <cstddef>

#include <takatori/util/exception.h>
#include <takatori/util/string_builder.h>

#include "details/count_elements.h"
#include "details/expand_subquery.h"
#include "details/insert_fences.h"
#include "details/query_size_limit_error.h"

namespace yugawara::analyzer {

using ::takatori::util::string_builder;
using ::takatori::util::throw_exception;

namespace {

void validate(std::string_view title, std::size_t value, std::size_t limit) {
    if (value <= limit) {
        return;
    }
    throw_exception(details::query_size_limit_error {
            string_builder {}
                    << "the query is too large: the total number of " << title
                    << " must be less than or equal to " << limit
                    << string_builder::to_string,
    });
}

void validate_query_size(::takatori::relation::graph_type const& graph, query_size_limits const& limits) {
    auto&& max_operators = limits.max_intermediate_operator_count();
    auto&& max_elements = limits.max_element_count();
    if (!max_operators && !max_elements) {
        return;
    }
    auto count = details::count_elements(graph);
    if (max_operators) {
        validate("operators", count.operators, *max_operators);
    }
    if (max_elements) {
        validate("operators, columns, and expressions", count.elements, *max_elements);
    }
}

} // namespace

remote::location_options& intermediate_plan_normalizer::location_options() noexcept {
    return location_options_;
}

remote::location_options const& intermediate_plan_normalizer::location_options() const noexcept {
    return location_options_;
}

::yugawara::query_size_limits& intermediate_plan_normalizer::query_size_limits() noexcept {
    return query_size_limits_;
}

::yugawara::query_size_limits const& intermediate_plan_normalizer::query_size_limits() const noexcept {
    return query_size_limits_;
}

std::vector<intermediate_plan_normalizer::diagnostic_type> intermediate_plan_normalizer::operator()(
        ::takatori::relation::graph_type& graph) {
    // NOTE: must be before expanding the shared query graphs, because the size may grow exponentially
    validate_query_size(graph, query_size_limits_);
    if (auto diagnostics = details::expand_subquery(graph); !diagnostics.empty()) {
        return diagnostics;
    }
    if (location_options_.symbol_location_query()) {
        // NOTE: fences must be placed before optimization, to prevent moving operators across the locations
        auto diagnostics = details::insert_fences(graph, location_options_);
        if (!diagnostics.empty() && !location_options_.allow_empty_operation_location()) {
            return diagnostics;
        }
        // NOTE: if empty locations are allowed, continues without fences, as if the locations were ignored
    }
    return {};
}

} // namespace yugawara::analyzer
