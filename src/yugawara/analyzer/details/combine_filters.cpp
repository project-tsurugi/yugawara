#include "combine_filters.h"

#include <memory>
#include <vector>

#include <takatori/relation/filter.h>

#include <takatori/util/downcast.h>
#include <takatori/util/optional_ptr.h>

#include <yugawara/analyzer/balanced_binary.h>

namespace yugawara::analyzer::details {

namespace relation = ::takatori::relation;
namespace scalar = ::takatori::scalar;

using ::takatori::util::optional_ptr;
using ::takatori::util::unsafe_downcast;

namespace {

template<class Port>
[[nodiscard]] optional_ptr<relation::filter> find_filter(optional_ptr<Port> port) {
    if (!port || port->owner().kind() != relation::filter::tag) {
        return {};
    }
    return unsafe_downcast<relation::filter>(port->owner());
}

void combine(relation::graph_type& graph, relation::filter& head) {
    std::vector<relation::filter*> rest {};
    for (auto next = find_filter(head.output().opposite()); next; next = find_filter(next->output().opposite())) {
        rest.emplace_back(next.get());
    }
    if (rest.empty()) {
        return;
    }

    std::vector<std::unique_ptr<scalar::expression>> terms {};
    terms.reserve(rest.size() + 1);
    terms.emplace_back(head.release_condition());
    for (auto* expr : rest) {
        terms.emplace_back(expr->release_condition());
    }
    head.condition(make_balanced_binary(scalar::binary_operator::conditional_and, std::move(terms)));

    auto downstream = rest.back()->output().opposite();
    for (auto* expr : rest) {
        expr->input().disconnect_all();
        expr->output().disconnect_all();
        graph.erase(*expr);
    }
    if (downstream) {
        head.output().connect_to(*downstream);
    }
}

} // namespace

void combine_filters(relation::graph_type& graph) {
    std::vector<relation::filter*> heads {};
    for (auto&& expr : graph) {
        if (expr.kind() == relation::filter::tag) {
            auto&& filter = unsafe_downcast<relation::filter>(expr);
            if (!find_filter(filter.input().opposite())) {
                heads.emplace_back(std::addressof(filter));
            }
        }
    }
    for (auto* head : heads) {
        combine(graph, *head);
    }
}

} // namespace yugawara::analyzer::details
