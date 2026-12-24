#include "stream_variable_availability.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

#include <takatori/relation/expression_kind.h>
#include <takatori/relation/intermediate/union.h>
#include <takatori/util/downcast.h>
#include <takatori/util/exception.h>

#include "stream_variable_flow_info.h"

namespace yugawara::analyzer::details {

namespace descriptor = ::takatori::descriptor;
namespace relation = ::takatori::relation;

using ::takatori::util::throw_exception;
using ::takatori::util::unsafe_downcast;

stream_variable_availability::stream_variable_availability(
        relation::graph_type const& graph,
        std::vector<descriptor::variable> const& targets) {
    if (targets.empty()) {
        return;
    }
    for (auto&& variable : targets) {
        add_target(variable);
    }

    std::vector<relation::expression const*> operators {};
    operators.reserve(graph.size());
    relation::sort_from_upstream(graph, [&](relation::expression const& expr) {
        operators.emplace_back(std::addressof(expr));
    });

    // NOTE: must be from downstream, because the sources may also be the output columns of the upstream union
    std::for_each(operators.rbegin(), operators.rend(), [&](auto* expr) {
        add_union_sources(*expr);
    });

    for (auto const* expr : operators) {
        // NOTE: the ports of the other operators are never referred from their downstream
        if (expr->input_ports().size() >= 2
                || expr->kind() == relation::expression_kind::join_find
                || expr->kind() == relation::expression_kind::join_scan) {
            for (auto&& port : expr->input_ports()) {
                available_.emplace(std::addressof(port), collect(port));
            }
        }
    }
}

bool stream_variable_availability::contains(
        input_port_type const& port,
        descriptor::variable const& variable) const {
    auto number = numbers_.find(variable);
    if (number == numbers_.end()) {
        throw_exception(std::invalid_argument { "the variable is not a target of the availability test" });
    }
    auto available = available_.find(std::addressof(port));
    if (available == available_.end()) {
        throw_exception(std::invalid_argument { "the port is not a target of the availability test" });
    }
    return available->second.test(number->second);
}

void stream_variable_availability::add_target(descriptor::variable const& variable) {
    numbers_.emplace(variable, numbers_.size());
}

void stream_variable_availability::add_union_sources(relation::expression const& expr) {
    if (expr.kind() != relation::intermediate::union_::tag) {
        return;
    }
    for (auto&& mapping : unsafe_downcast<relation::intermediate::union_>(expr).mappings()) {
        if (!numbers_.contains(mapping.destination())) {
            continue;
        }
        if (mapping.left()) {
            add_target(*mapping.left());
        }
        if (mapping.right()) {
            add_target(*mapping.right());
        }
    }
}

stream_variable_availability::variable_set stream_variable_availability::collect(input_port_type const& port) const {
    variable_set results { numbers_.size() };
    stream_variable_flow_info flow_info {};
    auto&& entry = flow_info.entry(port);
    entry.each([&](descriptor::variable const& variable) {
        if (auto it = numbers_.find(variable); it != numbers_.end()) {
            results.set(it->second);
        }
    });
    if (!entry.is_separator()) {
        for (auto&& upstream : entry.originator()->input_ports()) {
            results |= available_.at(std::addressof(upstream));
        }
    }
    return results;
}

} // namespace yugawara::analyzer::details
