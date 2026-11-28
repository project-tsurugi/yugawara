#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include <takatori/relation/expression.h>
#include <takatori/relation/details/sort_key_element.h>

namespace yugawara::analyzer::details {

/**
 * @brief represents that an operator only depends on the leading rows of its input in a specific order.
 * @details The optimizer may provide the input rows in the order (e.g. by reading an index in the order),
 *      and then may stop reading the rows after the leading ones.
 * @see find_row_prefix_requirement()
 */
struct row_prefix_requirement {
    /// @brief the sort key type.
    using sort_key = ::takatori::relation::details::sort_key_element;

    /// @brief the order of the input rows, as the stream variables of the input.
    std::vector<sort_key> sort_keys;

    /// @brief whether or not the operator has the row count.
    bool counted;

    /// @brief the immediate row count of the operator, or empty if it is absent or not immediate.
    std::optional<std::size_t> count;
};

/**
 * @brief returns the row prefix requirement of the given operator.
 * @details This returns the requirement for the following operators:
 *
 *      - `limit` which has sort keys, no group keys, and no effective start position (other than immediate `0`).
 *      - `aggregate` which has no group keys and exactly one aggregate function with the MIN/MAX optimization
 *        hint (see binding::aggregate_function_info::early_stop_order()).
 *        Its row count is `1`.
 *
 * @param expr the target operator
 * @return the requirement
 * @return empty if the operator does not have such the requirement
 */
[[nodiscard]] std::optional<row_prefix_requirement> find_row_prefix_requirement(
        ::takatori::relation::expression const& expr);

} // namespace yugawara::analyzer::details
