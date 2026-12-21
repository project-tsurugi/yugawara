#include <yugawara/variable/dispatch.h>

#include <cstddef>

#include <gtest/gtest.h>

#include <takatori/util/stack_guard.h>

#include <takatori/value/primitive.h>

namespace yugawara::variable {

class predicate_dispatch_test : public ::testing::Test {};

namespace v = takatori::value;

TEST_F(predicate_dispatch_test, switch) {
    struct cb {
        int operator()(comparison const&) { return 1; }
        int operator()(negation const&) { return 2; }
        int operator()(predicate const&) { return -1; }
    };
    comparison p1 {
            comparison_operator::equal,
            v::int4(1),
    };
    negation p2 {
            comparison {
                    comparison_operator::equal,
                    v::int4(1),
            },
    };
    quantification p3 {
            quantifier::any,
            comparison {
                    comparison_operator::equal,
                    v::int4(1),
            },
            negation {
                comparison {
                        comparison_operator::equal,
                        v::int4(1),
                },
            },
    };

    EXPECT_EQ(dispatch(cb {}, p1), 1);
    EXPECT_EQ(dispatch(cb {}, p2), 2);
    EXPECT_EQ(dispatch(cb {}, p3), -1);
}

TEST_F(predicate_dispatch_test, stack_guard) {
    // dispatches the same object again, so that the recursion goes only through dispatch()
    struct cb {
        std::size_t operator()(predicate const& object) { // NOLINT(misc-no-recursion)
            // keeps a frame for each level, so that the recursion is not optimized into a loop
            volatile char frame[64] {}; // NOLINT(*-avoid-c-arrays)
            frame[0] = 1;
            return dispatch(*this, object) + static_cast<std::size_t>(frame[0]);
        }
    };
    if (!::takatori::util::run_with_stack_guard([] { return ::takatori::util::is_stack_guard_active(); })) {
        GTEST_SKIP() << "the stack guard is disabled (ENABLE_STACK_GUARD=OFF)";
    }
    comparison value { comparison_operator::equal, v::int4(1) };
    predicate const& object = value;
    EXPECT_THROW(
            ::takatori::util::run_with_stack_guard([&] { return dispatch(cb {}, object); }, 256UL * 1024UL, 64UL * 1024UL),
            ::takatori::util::stack_guard_error);
}

} // namespace yugawara::variable
