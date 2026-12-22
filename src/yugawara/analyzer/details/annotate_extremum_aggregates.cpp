#include "annotate_extremum_aggregates.h"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>

#include <takatori/relation/scan.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/project.h>
#include <takatori/relation/buffer.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/join_scan.h>
#include <takatori/relation/apply.h>
#include <takatori/relation/intermediate/aggregate.h>
#include <takatori/relation/intermediate/distinct.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/limit.h>

#include <takatori/scalar/compare.h>
#include <takatori/scalar/match.h>
#include <takatori/scalar/unary.h>
#include <takatori/scalar/variable_reference.h>

#include <takatori/util/downcast.h>
#include <takatori/util/optional_ptr.h>
#include <takatori/util/ownership_reference.h>
#include <takatori/util/stack_guard.h>

#include <yugawara/binding/aggregate_function_info.h>
#include <yugawara/binding/extract.h>

#include "decompose_predicate.h"
#include "ordered_relation.h"

namespace yugawara::analyzer::details {

namespace descriptor = ::takatori::descriptor;
namespace relation = ::takatori::relation;
namespace scalar = ::takatori::scalar;

using ::takatori::util::optional_ptr;
using ::takatori::util::ownership_reference;
using ::takatori::util::unsafe_downcast;

namespace {

template<class Columns>
bool defines(Columns const& columns, descriptor::variable const& variable) {
    return std::any_of(columns.begin(), columns.end(), [&](auto const& column) {
        return column.variable() == variable;
    });
}

bool never_becomes_null(
        relation::expression::input_port_type& input,
        descriptor::variable const& variable);

bool is_not_nullable(optional_ptr<storage::column const> column) {
    return column && !column->criteria().nullity().nullable();
}

template<class Join>
bool never_becomes_null_in_index_join(Join& expr, descriptor::variable const& variable) {
    for (auto&& column : expr.columns()) {
        if (column.destination() == variable) {
            // NOTE: only inner joins never pad the columns of the index side with nulls
            return expr.operator_kind() == relation::join_kind::inner
                    && is_not_nullable(binding::extract_if<storage::column>(column.source()));
        }
    }
    return never_becomes_null(expr.left(), variable);
}

bool never_becomes_null_in_join(
        relation::intermediate::join& expr,
        descriptor::variable const& variable) {
    // NOTE: the columns from the outer side may be padded with nulls, so that we never look into such the sides
    bool left = false;
    bool right = false;
    switch (expr.operator_kind()) {
        case relation::join_kind::inner:
            left = true;
            right = true;
            break;
        case relation::join_kind::left_outer:
        case relation::join_kind::left_outer_at_most_one:
        case relation::join_kind::semi:
        case relation::join_kind::anti:
            left = true;
            break;
        case relation::join_kind::full_outer:
            break;
    }
    return (left && never_becomes_null(expr.left(), variable))
            || (right && never_becomes_null(expr.right(), variable));
}

bool is_variable(scalar::expression const& expr, descriptor::variable const& variable) {
    return expr.kind() == scalar::variable_reference::tag
            && unsafe_downcast<scalar::variable_reference>(expr).variable() == variable;
}

/**
 * @brief returns whether or not the given predicate term is never true when the given variable is null.
 * @details This only considers the following terms which refer to the variable directly:
 *
 *      - equality and ordering comparisons (`=`, `<>`, `<`, `<=`, `>`, and `>=`)
 *      - matches (e.g. `LIKE`) of the variable
 *      - `IS NOT NULL` of the variable
 *
 * @param term the predicate term
 * @param variable the target variable
 * @return true if the term is never true when the variable is null
 * @return false otherwise, or it is not sure
 */
bool rejects_null(scalar::expression const& term, descriptor::variable const& variable) {
    switch (term.kind()) {
        case scalar::compare::tag: {
            auto&& compare = unsafe_downcast<scalar::compare>(term);
            switch (compare.operator_kind()) {
                case scalar::comparison_operator::equal:
                case scalar::comparison_operator::not_equal:
                case scalar::comparison_operator::less:
                case scalar::comparison_operator::less_equal:
                case scalar::comparison_operator::greater:
                case scalar::comparison_operator::greater_equal:
                    return is_variable(compare.left(), variable) || is_variable(compare.right(), variable);
                default:
                    // NOTE: `IS [NOT] DISTINCT FROM` may be true even if the variable is null
                    return false;
            }
        }
        case scalar::match::tag:
            return is_variable(unsafe_downcast<scalar::match>(term).input(), variable);
        case scalar::unary::tag: {
            auto&& unary = unsafe_downcast<scalar::unary>(term);
            if (unary.operator_kind() != scalar::unary_operator::conditional_not
                    || unary.operand().kind() != scalar::unary::tag) {
                return false;
            }
            auto&& operand = unsafe_downcast<scalar::unary>(unary.operand());
            return operand.operator_kind() == scalar::unary_operator::is_null
                    && is_variable(operand.operand(), variable);
        }
        default:
            return false;
    }
}

/**
 * @brief returns whether or not the given filter removes the rows whose given variable is null.
 * @details This only considers each term of the conjunctive condition (see rejects_null()).
 * @param expr the filter
 * @param variable the target variable
 * @return true if the filter removes the rows whose variable is null
 * @return false otherwise, or it is not sure
 */
bool rejects_null(relation::filter& expr, descriptor::variable const& variable) {
    bool result = false;
    // NOTE: this never modifies the condition; the overload with ownership is used because the other one
    // passes nothing if the condition is not a conjunction
    decompose_predicate(expr.ownership_condition(), [&](ownership_reference<scalar::expression>&& term) {
        result = result || rejects_null(*term, variable);
    });
    return result;
}

/**
 * @brief returns whether or not the given variable never becomes null in the given input.
 * @details This follows the operators which pass the variable as is, up to the table column which defines the
 *      variable, and then returns whether or not the column is not nullable.
 *      If this finds a `filter` which removes the rows whose variable is null on the way, this returns `true`
 *      (see rejects_null()).
 *      This never looks into the sides of outer joins which may be padded with nulls, and returns `false`
 *      at the operators which define other variables (e.g. `project` which defines the variable, `aggregate`,
 *      `union`, and `escape`).
 * @param input the input port of the operator which refers the variable
 * @param variable the target variable
 * @return true if the variable never becomes null
 * @return false if the variable may become null, or it is not sure
 */
bool never_becomes_null(
        relation::expression::input_port_type& input,
        descriptor::variable const& variable) {
    ::takatori::util::check_stack_guard();
    auto upstream = input.opposite();
    if (!upstream) {
        return false;
    }
    auto&& expr = upstream->owner();
    switch (expr.kind()) {
        case relation::scan::tag:
            return is_not_nullable(find_source_column(unsafe_downcast<relation::scan>(expr), variable));
        case relation::filter::tag: {
            auto&& filter = unsafe_downcast<relation::filter>(expr);
            if (rejects_null(filter, variable)) {
                return true;
            }
            return never_becomes_null(filter.input(), variable);
        }
        case relation::buffer::tag:
            return never_becomes_null(unsafe_downcast<relation::buffer>(expr).input(), variable);
        case relation::intermediate::limit::tag:
            return never_becomes_null(unsafe_downcast<relation::intermediate::limit>(expr).input(), variable);
        case relation::intermediate::distinct::tag:
            return never_becomes_null(unsafe_downcast<relation::intermediate::distinct>(expr).input(), variable);
        case relation::project::tag: {
            auto&& project = unsafe_downcast<relation::project>(expr);
            if (defines(project.columns(), variable)) {
                return false;
            }
            return never_becomes_null(project.input(), variable);
        }
        case relation::apply::tag: {
            auto&& apply = unsafe_downcast<relation::apply>(expr);
            if (defines(apply.columns(), variable)) {
                return false;
            }
            return never_becomes_null(apply.input(), variable);
        }
        case relation::join_find::tag:
            return never_becomes_null_in_index_join(unsafe_downcast<relation::join_find>(expr), variable);
        case relation::join_scan::tag:
            return never_becomes_null_in_index_join(unsafe_downcast<relation::join_scan>(expr), variable);
        case relation::intermediate::join::tag:
            return never_becomes_null_in_join(unsafe_downcast<relation::intermediate::join>(expr), variable);
        default:
            return false;
    }
}

/**
 * @brief returns the optimization hint of the early stop for the given function call.
 * @param info the function information
 * @param input the input port of the aggregate operator
 * @param argument the argument of the function call
 * @return the order of the input rows (see binding::aggregate_function_info::early_stop_order())
 * @return empty if the function call cannot have the hint
 */
std::optional<relation::sort_direction> find_early_stop_order(
        binding::aggregate_function_info const& info,
        relation::expression::input_port_type& input,
        descriptor::variable const& argument) {
    using well_known_kind = binding::aggregate_function_info::well_known_kind;
    auto well_known = info.well_known();
    if (!well_known) {
        return {};
    }
    switch (*well_known) {
        case well_known_kind::min:
            // NOTE: nulls are the smallest values, so that the first row in ascending order may have null
            if (!never_becomes_null(input, argument)) {
                return {};
            }
            return relation::sort_direction::ascendant;
        case well_known_kind::max:
            // NOTE: nulls never come first in descending order
            return relation::sort_direction::descendant;
        case well_known_kind::count_rows:
        case well_known_kind::count:
        case well_known_kind::count_distinct:
            return {};
    }
    std::abort();
}

void process(relation::intermediate::aggregate& expr) {
    if (!expr.group_keys().empty() || expr.columns().size() != 1) {
        return;
    }
    auto&& column = expr.columns().front();
    if (column.arguments().size() != 1) {
        return;
    }
    auto&& info = binding::unwrap(column.function());
    if (info.early_stop_order()) {
        return;
    }
    auto order = find_early_stop_order(info, expr.input(), column.arguments().front());
    if (!order) {
        return;
    }
    column.function() = binding::wrap(std::make_shared<binding::aggregate_function_info>(
            info.shared_declaration(),
            info.well_known(),
            order));
}

} // namespace

void annotate_extremum_aggregates(relation::graph_type& graph) {
    for (auto&& expr : graph) {
        if (expr.kind() == relation::intermediate::aggregate::tag) {
            process(unsafe_downcast<relation::intermediate::aggregate>(expr));
        }
    }
}

} // namespace yugawara::analyzer::details
