#include <yugawara/analyzer/balanced_binary.h>

#include <cstddef>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include <takatori/document/basic_document.h>

#include <takatori/scalar/binary.h>

#include <takatori/util/clonable.h>
#include <takatori/util/downcast.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer {

// import test utils
using namespace ::yugawara::testing;

class balanced_binary_test : public ::testing::Test {
protected:
    static constexpr auto op = scalar::binary_operator::conditional_or;

    static std::vector<std::unique_ptr<scalar::expression>> operands(std::size_t count) {
        std::vector<std::unique_ptr<scalar::expression>> results {};
        results.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            results.emplace_back(::takatori::util::clone_unique(constant(static_cast<int>(i))));
        }
        return results;
    }
};

TEST_F(balanced_binary_test, empty) {
    EXPECT_EQ(make_balanced_binary(op, {}), nullptr);
}

TEST_F(balanced_binary_test, single) {
    auto terms = operands(1);
    auto* origin = terms.front().get();
    auto result = make_balanced_binary(op, std::move(terms));
    EXPECT_EQ(result.get(), origin);
}

TEST_F(balanced_binary_test, order_and_depth) {
    std::size_t max_depth = 0; // = ceil(log2(count))
    for (std::size_t count = 1; count <= 100; ++count) {
        if (count > (std::size_t { 1 } << max_depth)) {
            ++max_depth;
        }
        auto result = make_balanced_binary(op, operands(count));
        ASSERT_TRUE(result) << count;

        auto terms = connected_terms(*result, op);
        ASSERT_EQ(terms.size(), count);
        for (std::size_t i = 0; i < count; ++i) {
            EXPECT_EQ(*terms[i], constant(static_cast<int>(i))) << count;
        }
        EXPECT_LE(depth_of(*result, op), max_depth) << count;
    }
}

TEST_F(balanced_binary_test, region) {
    ::takatori::document::basic_document document { "testing", "0123456789" };
    ::takatori::document::region operand_region { document, 1, 2 };
    ::takatori::document::region region { document, 3, 8 };

    // NOTE: both sides of the root are always binary expressions if there are 4 operands
    auto terms = operands(4);
    for (auto&& term : terms) {
        term->region() = operand_region;
    }
    auto result = make_balanced_binary(op, std::move(terms), region);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->region(), region);
    auto&& root = downcast<scalar::binary>(*result);
    EXPECT_EQ(root.left().region(), region);
    EXPECT_EQ(root.right().region(), region);
    for (auto const* term : connected_terms(*result, op)) {
        EXPECT_EQ(term->region(), operand_region);
    }
}

} // namespace yugawara::analyzer
