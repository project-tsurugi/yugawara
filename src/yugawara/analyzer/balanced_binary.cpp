#include <yugawara/analyzer/balanced_binary.h>

#include <cstddef>
#include <utility>

#include <takatori/scalar/binary.h>

#include <takatori/util/assertion.h>

namespace yugawara::analyzer {

namespace scalar = ::takatori::scalar;

namespace {

// This is recursive but does not need check_stack_guard():
// it halves the operands at each level, so that the depth is at most ceil(log2(N)).
std::unique_ptr<scalar::expression> connect(
        scalar::binary_operator operator_kind,
        std::vector<std::unique_ptr<scalar::expression>>& operands,
        std::size_t begin,
        std::size_t count,
        ::takatori::document::region region) {
    if (count == 1) {
        BOOST_ASSERT(operands[begin] != nullptr); // NOLINT
        return std::move(operands[begin]);
    }
    // the left operand takes the extra one: a, b, c -> (a, b), c
    auto right_count = count / 2;
    auto left_count = count - right_count;
    auto left = connect(operator_kind, operands, begin, left_count, region);
    auto right = connect(operator_kind, operands, begin + left_count, right_count, region);
    auto result = std::make_unique<scalar::binary>(operator_kind, std::move(left), std::move(right));
    result->region() = region;
    return result;
}

} // namespace

std::unique_ptr<scalar::expression> make_balanced_binary(
        scalar::binary_operator operator_kind,
        std::vector<std::unique_ptr<scalar::expression>> operands,
        ::takatori::document::region region) {
    if (operands.empty()) {
        return {};
    }
    return connect(operator_kind, operands, 0, operands.size(), region);
}

} // namespace yugawara::analyzer
