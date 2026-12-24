#include <yugawara/analyzer/details/combine_filters.h>

#include <gtest/gtest.h>

#include <takatori/relation/emit.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/project.h>
#include <takatori/relation/scan.h>

#include <takatori/util/downcast.h>

#include <yugawara/binding/factory.h>
#include <yugawara/storage/configurable_provider.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using ::takatori::util::downcast;

class combine_filters_test : public ::testing::Test {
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
    descriptor::variable c0 = bindings.stream_variable("c0");

    relation::filter& filter(relation::expression::output_port_type& upstream, int value) {
        auto&& result = r.insert(relation::filter { compare(varref(c0), constant(value)) });
        upstream >> result.input();
        return result;
    }
};

TEST_F(combine_filters_test, adjacent) {
    // scan - f0 - f1 - f2 - emit => scan - filter(f0 AND (f1 AND f2)) - emit
    auto&& in = r.insert(relation::scan { bindings(*i0), { { t0c0, c0 } } });
    auto&& f0 = filter(in.output(), 0);
    auto&& f1 = filter(f0.output(), 1);
    auto&& f2 = filter(f1.output(), 2);
    auto&& out = r.insert(relation::emit { c0 });
    f2.output() >> out.input();

    combine_filters(r);

    ASSERT_EQ(r.size(), 3);
    auto&& f = next<relation::filter>(in.output());
    ASSERT_TRUE(f.output().opposite());
    EXPECT_EQ(std::addressof(f.output().opposite()->owner()), std::addressof(out));

    // NOTE: only the order of the terms is important
    std::vector<scalar::expression const*> terms {};
    auto collect = [&](auto&& self, scalar::expression const& expr) -> void {
        if (expr.kind() == scalar::binary::tag) {
            auto&& binary = downcast<scalar::binary>(expr);
            EXPECT_EQ(binary.operator_kind(), scalar::binary_operator::conditional_and);
            self(self, binary.left());
            self(self, binary.right());
            return;
        }
        terms.emplace_back(std::addressof(expr));
    };
    collect(collect, f.condition());
    ASSERT_EQ(terms.size(), 3);
    EXPECT_EQ(*terms[0], compare(varref(c0), constant(0)));
    EXPECT_EQ(*terms[1], compare(varref(c0), constant(1)));
    EXPECT_EQ(*terms[2], compare(varref(c0), constant(2)));
}

TEST_F(combine_filters_test, separated) {
    // scan - f0 - project - f1 - emit
    auto c1 = bindings.stream_variable("c1");
    auto&& in = r.insert(relation::scan { bindings(*i0), { { t0c0, c0 } } });
    auto&& f0 = filter(in.output(), 0);
    auto&& project = r.insert(relation::project { relation::project::column { c1, varref(c0) } });
    f0.output() >> project.input();
    auto&& f1 = filter(project.output(), 1);
    f1.output() >> r.insert(relation::emit { c0 }).input();

    combine_filters(r);

    ASSERT_EQ(r.size(), 5);
    EXPECT_EQ(f0.condition(), compare(varref(c0), constant(0)));
    EXPECT_EQ(f1.condition(), compare(varref(c0), constant(1)));
}

} // namespace yugawara::analyzer::details
