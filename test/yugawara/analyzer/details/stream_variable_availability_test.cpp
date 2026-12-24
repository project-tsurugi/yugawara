#include <yugawara/analyzer/details/stream_variable_availability.h>

#include <stdexcept>

#include <gtest/gtest.h>

#include <takatori/relation/graph.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/emit.h>

#include <takatori/relation/intermediate/escape.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/union.h>

#include <yugawara/binding/factory.h>
#include <yugawara/storage/configurable_provider.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

class stream_variable_availability_test : public ::testing::Test {
protected:
    binding::factory bindings;
    storage::configurable_provider storages;

    std::shared_ptr<storage::table> t0 = storages.add_table({
            "T0",
            {
                    { "C0", t::int4() },
            },
    });
    descriptor::variable t0c0 = bindings(t0->columns()[0]);
    std::shared_ptr<storage::index> i0 = storages.add_index({ t0, "I0", });

    relation::graph_type r;

    relation::scan& scan(descriptor::variable const& c0) {
        return r.insert(relation::scan { bindings(*i0), { { t0c0, c0 } } });
    }

    relation::intermediate::join& join(
            relation::expression::output_port_type& left,
            relation::expression::output_port_type& right) {
        auto&& result = r.insert(relation::intermediate::join { relation::join_kind::inner });
        left >> result.left();
        right >> result.right();
        return result;
    }
};

TEST_F(stream_variable_availability_test, join_nested) {
    // (a JOIN b) JOIN c
    auto a = bindings.stream_variable("a");
    auto b = bindings.stream_variable("b");
    auto c = bindings.stream_variable("c");
    auto&& r0 = join(scan(a).output(), scan(b).output());
    auto&& r1 = join(r0.output(), scan(c).output());
    r1.output() >> r.insert(relation::emit { a }).input();

    stream_variable_availability availability { r, { a, b, c } };
    EXPECT_TRUE(availability.contains(r0.left(), a));
    EXPECT_FALSE(availability.contains(r0.left(), b));
    EXPECT_FALSE(availability.contains(r0.left(), c));
    EXPECT_FALSE(availability.contains(r0.right(), a));
    EXPECT_TRUE(availability.contains(r0.right(), b));

    EXPECT_TRUE(availability.contains(r1.left(), a));
    EXPECT_TRUE(availability.contains(r1.left(), b));
    EXPECT_FALSE(availability.contains(r1.left(), c));
    EXPECT_FALSE(availability.contains(r1.right(), a));
    EXPECT_TRUE(availability.contains(r1.right(), c));
}

TEST_F(stream_variable_availability_test, union_source) {
    // ((a JOIN b) UNION c) JOIN d, where only the output of union is given as the target
    auto a = bindings.stream_variable("a");
    auto b = bindings.stream_variable("b");
    auto c = bindings.stream_variable("c");
    auto d = bindings.stream_variable("d");
    auto x = bindings.stream_variable("x");
    auto&& r0 = join(scan(a).output(), scan(b).output());
    auto&& r1 = r.insert(relation::intermediate::union_ { { b, c, x } });
    r0.output() >> r1.left();
    scan(c).output() >> r1.right();
    auto&& r2 = join(r1.output(), scan(d).output());
    r2.output() >> r.insert(relation::emit { x }).input();

    stream_variable_availability availability { r, { x } };
    EXPECT_TRUE(availability.contains(r2.left(), x));
    EXPECT_FALSE(availability.contains(r2.right(), x));
    EXPECT_FALSE(availability.contains(r0.left(), b));
    EXPECT_TRUE(availability.contains(r0.right(), b));
}

TEST_F(stream_variable_availability_test, escape) {
    // escape(a -> x) JOIN b
    auto a = bindings.stream_variable("a");
    auto b = bindings.stream_variable("b");
    auto x = bindings.stream_variable("x");
    auto&& r0 = r.insert(relation::intermediate::escape { { a, x } });
    scan(a).output() >> r0.input();
    auto&& r1 = join(r0.output(), scan(b).output());
    r1.output() >> r.insert(relation::emit { x }).input();

    stream_variable_availability availability { r, { a, x } };
    EXPECT_TRUE(availability.contains(r1.left(), x));
    EXPECT_FALSE(availability.contains(r1.left(), a));
}

TEST_F(stream_variable_availability_test, union_nested) {
    // ((a UNION b) UNION c) JOIN d, where only the output of the outermost union is given as the target
    auto a = bindings.stream_variable("a");
    auto b = bindings.stream_variable("b");
    auto c = bindings.stream_variable("c");
    auto d = bindings.stream_variable("d");
    auto x = bindings.stream_variable("x");
    auto y = bindings.stream_variable("y");
    auto&& r0 = r.insert(relation::intermediate::union_ { { a, b, x } });
    scan(a).output() >> r0.left();
    scan(b).output() >> r0.right();
    auto&& r1 = r.insert(relation::intermediate::union_ { { x, c, y } });
    r0.output() >> r1.left();
    scan(c).output() >> r1.right();
    auto&& r2 = join(r1.output(), scan(d).output());
    r2.output() >> r.insert(relation::emit { y }).input();

    stream_variable_availability availability { r, { y } };
    EXPECT_TRUE(availability.contains(r2.left(), y));
    EXPECT_TRUE(availability.contains(r1.left(), x));
    EXPECT_FALSE(availability.contains(r1.right(), x));
    EXPECT_TRUE(availability.contains(r0.left(), a));
    EXPECT_TRUE(availability.contains(r0.right(), b));
}

TEST_F(stream_variable_availability_test, not_target) {
    auto a = bindings.stream_variable("a");
    auto b = bindings.stream_variable("b");
    auto&& r0 = join(scan(a).output(), scan(b).output());
    auto&& r1 = r.insert(relation::emit { a });
    r0.output() >> r1.input();

    stream_variable_availability availability { r, { a } };
    EXPECT_TRUE(availability.contains(r0.left(), a));
    EXPECT_THROW((void) availability.contains(r0.left(), b), std::invalid_argument);
    EXPECT_THROW((void) availability.contains(r1.input(), a), std::invalid_argument);

    stream_variable_availability empty { r, {} };
    EXPECT_THROW((void) empty.contains(r0.left(), a), std::invalid_argument);
}

} // namespace yugawara::analyzer::details
