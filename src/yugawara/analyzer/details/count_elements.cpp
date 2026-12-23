#include "count_elements.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>

#include <takatori/scalar/walk.h>

#include <takatori/relation/apply.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/write.h>
#include <takatori/relation/project.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/values.h>
#include <takatori/relation/intermediate/aggregate.h>
#include <takatori/relation/intermediate/extension.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/union.h>
#include <takatori/relation/intermediate/difference.h>
#include <takatori/relation/intermediate/distinct.h>
#include <takatori/relation/intermediate/escape.h>
#include <takatori/relation/intermediate/intersection.h>
#include <takatori/relation/intermediate/limit.h>

#include <takatori/util/downcast.h>
#include <takatori/util/stack_guard.h>

#include <yugawara/extension/relation/subquery.h>
#include <yugawara/extension/scalar/exists.h>
#include <yugawara/extension/scalar/quantified_compare.h>
#include <yugawara/extension/scalar/subquery.h>

namespace yugawara::analyzer::details {

namespace {

namespace relation = ::takatori::relation;
namespace scalar = ::takatori::scalar;

using ::takatori::util::unsafe_downcast;

class engine {
public:
    void operator()(scalar::expression const&) noexcept {
        ++count_.elements;
    }

    void operator()(scalar::extension const& expr) {
        ++count_.elements;
        if (expr.extension_id() == extension::scalar::subquery::extension_tag) {
            process(unsafe_downcast<extension::scalar::subquery>(expr).query_graph());
        } else if (expr.extension_id() == extension::scalar::exists::extension_tag) {
            process(unsafe_downcast<extension::scalar::exists>(expr).query_graph());
        } else if (expr.extension_id() == extension::scalar::quantified_compare::extension_tag) {
            auto&& compare = unsafe_downcast<extension::scalar::quantified_compare>(expr);
            scalar::walk(*this, compare.left());
            process(compare.query_graph());
        }
    }

    void process(relation::graph_type const& graph) {
        ::takatori::util::check_stack_guard();
        for (auto&& expr : graph) {
            ++count_.operators;
            ++count_.elements;
            process(expr);
        }
    }

    [[nodiscard]] element_count count() const noexcept {
        return count_;
    }

private:
    // NOTE: the counts may grow exponentially by the nested references, so that they must be saturated
    static constexpr std::size_t max_count = std::numeric_limits<std::size_t>::max() / 4;

    element_count count_ {};

    // NOTE: remembers the counts of the shared query graphs, to visit each of them just once
    std::unordered_map<relation::graph_type const*, element_count> shared_graphs_ {};

    void process_shared(relation::graph_type const& graph) {
        auto it = shared_graphs_.find(std::addressof(graph));
        if (it == shared_graphs_.end()) {
            auto outer = std::exchange(count_, {});
            process(graph);
            auto inner = std::exchange(count_, outer);
            it = shared_graphs_.emplace(std::addressof(graph), inner).first;
        }
        auto&& inner = it->second;
        count_.operators = std::min(count_.operators + inner.operators, max_count);
        count_.elements = std::min(count_.elements + inner.elements, max_count);
    }

    void process(relation::expression const& expr) {
        switch (expr.kind()) {
            case relation::expression_kind::scan:
                count_.elements += unsafe_downcast<relation::scan>(expr).columns().size();
                break;
            case relation::expression_kind::values: {
                auto&& values = unsafe_downcast<relation::values>(expr);
                count_.elements += values.columns().size();
                for (auto&& row : values.rows()) {
                    for (auto&& element : row.elements()) {
                        scalar::walk(*this, element);
                    }
                }
                break;
            }
            case relation::expression_kind::project:
                for (auto&& column : unsafe_downcast<relation::project>(expr).columns()) {
                    ++count_.elements;
                    scalar::walk(*this, column.value());
                }
                break;
            case relation::expression_kind::filter:
                scalar::walk(*this, unsafe_downcast<relation::filter>(expr).condition());
                break;
            case relation::expression_kind::apply: {
                auto&& apply = unsafe_downcast<relation::apply>(expr);
                count_.elements += apply.columns().size();
                for (auto&& argument : apply.arguments()) {
                    scalar::walk(*this, argument);
                }
                break;
            }
            case relation::expression_kind::join_relation:
                if (auto condition = unsafe_downcast<relation::intermediate::join>(expr).condition()) {
                    scalar::walk(*this, *condition);
                }
                break;
            case relation::expression_kind::aggregate_relation: {
                auto&& aggregate = unsafe_downcast<relation::intermediate::aggregate>(expr);
                count_.elements += aggregate.group_keys().size() + aggregate.columns().size();
                break;
            }
            case relation::expression_kind::union_relation:
                count_.elements += unsafe_downcast<relation::intermediate::union_>(expr).mappings().size();
                break;
            case relation::expression_kind::extension:
                if (unsafe_downcast<relation::intermediate::extension>(expr).extension_id() == extension::relation::subquery::extension_tag) {
                    auto&& subquery = unsafe_downcast<extension::relation::subquery>(expr);
                    count_.elements += subquery.mappings().size();
                    process_shared(subquery.query_graph());
                }
                break;
            case relation::expression_kind::distinct_relation:
                count_.elements += unsafe_downcast<relation::intermediate::distinct>(expr).group_keys().size();
                break;
            case relation::expression_kind::limit_relation: {
                auto&& limit = unsafe_downcast<relation::intermediate::limit>(expr);
                count_.elements += limit.group_keys().size() + limit.sort_keys().size();
                break;
            }
            case relation::expression_kind::intersection_relation:
                count_.elements += unsafe_downcast<relation::intermediate::intersection>(expr).group_key_pairs().size();
                break;
            case relation::expression_kind::difference_relation:
                count_.elements += unsafe_downcast<relation::intermediate::difference>(expr).group_key_pairs().size();
                break;
            case relation::expression_kind::escape:
                count_.elements += unsafe_downcast<relation::intermediate::escape>(expr).mappings().size();
                break;
            case relation::expression_kind::emit:
                count_.elements += unsafe_downcast<relation::emit>(expr).columns().size();
                break;
            case relation::expression_kind::write: {
                auto&& write = unsafe_downcast<relation::write>(expr);
                count_.elements += write.keys().size() + write.columns().size();
                break;
            }
            default:
                break;
        }
    }
};

} // namespace

element_count count_elements(scalar::expression const& expression) {
    engine e {};
    scalar::walk(e, expression);
    return e.count();
}

element_count count_elements(relation::graph_type const& graph) {
    engine e {};
    e.process(graph);
    return e.count();
}

} // namespace yugawara::analyzer::details
