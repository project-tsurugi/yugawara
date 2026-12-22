#pragma once

#include <memory>
#include <vector>

#include <takatori/document/region.h>

#include <takatori/scalar/binary_operator.h>
#include <takatori/scalar/expression.h>

namespace yugawara::analyzer {

/**
 * @brief connects the operands with the binary operator, as a balanced tree.
 * @details This keeps the order of the operands: the operands appear in the resulting tree from left to right.
 *      This puts at most `ceil(log2(N))` levels of new binary expressions over `N` operands,
 *      while connecting them one by one puts `N-1` levels. The operands themselves are never rearranged,
 *      even if they are also connected by the same operator.
 *      Recursive operations on expressions consume the stack in proportion to the depth of the tree,
 *      so that the operands should be connected by this function if the number of them is not limited.
 * @param operator_kind the operator kind, must be associative (e.g. `conditional_and` and `conditional_or`)
 * @param operands the operands, must not contain empty ones
 * @param region the document region of the individual binary expressions which this function creates,
 *      or empty if it is unknown. The regions of the operands are not changed.
 * @return the connected expression
 * @return the operand itself if there is only one operand
 * @return empty if there are no operands
 */
[[nodiscard]] std::unique_ptr<::takatori::scalar::expression> make_balanced_binary(
        ::takatori::scalar::binary_operator operator_kind,
        std::vector<std::unique_ptr<::takatori::scalar::expression>> operands,
        ::takatori::document::region region = {});

} // namespace yugawara::analyzer
