#include <yugawara/analyzer/details/rewrite_join.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <takatori/plan/forward.h>

#include <takatori/relation/graph.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/join_scan.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/distinct.h>

#include <takatori/util/clonable.h>

#include <yugawara/binding/extract.h>
#include <yugawara/binding/factory.h>
#include <yugawara/extension/relation/fence.h>
#include <yugawara/storage/configurable_provider.h>

#include <yugawara/analyzer/parametric_index_estimator.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using ::takatori::scalar::comparison_operator;

class rewrite_join_test: public ::testing::Test {
protected:
    using semantics = ::takatori::relation::comparison_semantics_kind;

    binding::factory bindings {};

    storage::configurable_provider storages;

    std::shared_ptr<storage::table> t0 = storages.add_table({
            "T0",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4() },
                    { "C2", t::int4() },
            },
    });
    storage::column const& t0c0 = t0->columns()[0];
    storage::column const& t0c1 = t0->columns()[1];
    storage::column const& t0c2 = t0->columns()[2];

    std::shared_ptr<storage::index> i0 = storages.add_index({ t0, "I0", });

    std::shared_ptr<storage::table> t1 = storages.add_table({
            "T1",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4() },
                    { "C2", t::int4() },
            },
    });
    storage::column const& t1c0 = t1->columns()[0];
    storage::column const& t1c1 = t1->columns()[1];
    storage::column const& t1c2 = t1->columns()[2];

    std::shared_ptr<storage::index> i1 = storages.add_index({ t1, "I1", });

    void apply(relation::graph_type& graph) {
        apply_custom(graph, true);
    }

    void apply_custom(relation::graph_type& graph, bool enable_join_scan) {
        parametric_index_estimator estimator {};
        index_selection_parameters parameters {};
        flow_volume_info vinfo {};
        rewrite_join(graph, estimator, parameters, vinfo, enable_join_scan);
    }
};

template<class T, class U = T>
static bool eq(::takatori::util::sequence_view<T const> actual, std::initializer_list<U const> expect) {
    return std::equal(actual.begin(), actual.end(), expect.begin(), expect.end());
}

TEST_F(rewrite_join_test, stay) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
}

TEST_F(rewrite_join_test, right_direct) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[0].destination(), cr0);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_direct_is_not_distinct_from) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0, comparison_operator::is_not_distinct_from),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[0].destination(), cr0);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::binary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_direct) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inr.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[0].destination(), cl0);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cr0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_direct_is_not_distinct_from) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0, comparison_operator::is_not_distinct_from),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inr.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[0].destination(), cl0);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cr0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::binary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_indirect) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t1c1));
    EXPECT_EQ(result.columns()[0].destination(), cr0);
    EXPECT_EQ(result.columns()[1].destination(), cr1);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);
    EXPECT_EQ(result.keys()[1].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_indirect_is_not_distinct_from) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1), comparison_operator::is_not_distinct_from),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t1c1));
    EXPECT_EQ(result.columns()[0].destination(), cr0);
    EXPECT_EQ(result.columns()[1].destination(), cr1);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::binary);
    EXPECT_EQ(result.keys()[1].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_indirect) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cl1), constant(1)),
    });
    inl.output() >> filter.input();
    filter.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[1],
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inr.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), cl0);
    EXPECT_EQ(result.columns()[1].destination(), cl1);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cr0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);
    EXPECT_EQ(result.keys()[1].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_indirect_is_not_distinct_from) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cl1), constant(1), comparison_operator::is_not_distinct_from),
    });
    inl.output() >> filter.input();
    filter.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[1],
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inr.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), cl0);
    EXPECT_EQ(result.columns()[1].destination(), cl1);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cr0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::binary);
    EXPECT_EQ(result.keys()[1].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_interfare) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& interfare = r.insert(relation::intermediate::distinct {
            { cr0 },
    });

    inl.output() >> join.left();
    inr.output() >> interfare.input();
    interfare.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_GT(interfare.output(), result.right());
}

TEST_F(rewrite_join_test, left_interfare) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& interfare = r.insert(relation::intermediate::distinct {
            { cl0 },
    });

    inl.output() >> interfare.input();
    interfare.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_GT(interfare.output(), result.left());
}

TEST_F(rewrite_join_test, right_direct_outer) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer);

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[0].destination(), cr0);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_direct_outer_at_most_one) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer_at_most_one,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer_at_most_one);

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[0].destination(), cr0);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_direct_outer) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 4);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer);
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
}

TEST_F(rewrite_join_test, right_indirect_outer) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    // NOTE: the filter only refers the right columns, so that it can be merged into the index join
    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cl0));

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_indirect_outer_at_most_one) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer_at_most_one,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    // NOTE: the filter only refers the right columns, so that it can be merged into the index join
    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer_at_most_one);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cl0));

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_direct_outer_at_most_one) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer_at_most_one,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 4);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer_at_most_one);
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
}

TEST_F(rewrite_join_test, left_indirect_outer) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cl1), constant(1)),
    });
    inl.output() >> filter.input();
    filter.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[1],
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer);
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_EQ(filter.condition(), compare(varref(cl1), constant(1)));
}

TEST_F(rewrite_join_test, left_indirect_outer_at_most_one) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer_at_most_one,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cl1), constant(1)),
    });
    inl.output() >> filter.input();
    filter.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[1],
                    t0->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer_at_most_one);
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_EQ(filter.condition(), compare(varref(cl1), constant(1)));
}

TEST_F(rewrite_join_test, right_direct_semi) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::semi,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::semi);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_indirect_semi) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::semi,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::semi);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cl0));

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_direct_anti) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::anti,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::anti);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, right_indirect_anti) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::anti,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    // NOTE: the filter only refers the right columns, so that it can be merged into the index join
    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    EXPECT_EQ(result.operator_kind(), relation::join_kind::anti);

    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].value(), varref(cl0));

    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, left_direct_semi) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::semi,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    // the semi join never rewrites its left input
    ASSERT_EQ(r.size(), 4);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.operator_kind(), relation::join_kind::semi);
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
}

TEST_F(rewrite_join_test, join_scan) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            land(compare(constant(0), varref(cr0), comparison_operator::less),
                    compare(cr0, cl0, comparison_operator::less_equal)),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_scan>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 1);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[0].destination(), cr0);

    ASSERT_EQ(result.lower().keys().size(), 1);
    EXPECT_EQ(result.lower().keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.lower().keys()[0].value(), constant(0));
    ASSERT_EQ(result.lower().kind(), relation::endpoint_kind::prefixed_exclusive);

    ASSERT_EQ(result.upper().keys().size(), 1);
    EXPECT_EQ(result.upper().keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.upper().keys()[0].value(), varref(cl0));
    ASSERT_EQ(result.upper().kind(), relation::endpoint_kind::prefixed_inclusive);

    EXPECT_EQ(result.condition(), land(boolean(true), boolean(true)));
}

TEST_F(rewrite_join_test, join_scan_constant_range) {
    storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
            },
    });
    // the range is same for every left row, so that it must not be the right input of join_scan
    for (auto kind : {
            relation::join_kind::inner,
            relation::join_kind::semi,
            relation::join_kind::anti,
            relation::join_kind::left_outer,
            relation::join_kind::left_outer_at_most_one,
    }) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto&& inl = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                },
        });
        auto cr0 = bindings.stream_variable("cr0");
        auto cr1 = bindings.stream_variable("cr1");
        auto&& inr = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                        { bindings(t1c1), cr1 },
                },
        });
        auto&& filter = r.insert(relation::filter {
                compare(varref(cr1), constant(100), comparison_operator::less),
        });
        auto&& join = r.insert(relation::intermediate::join {
                kind,
                compare(cl0, cr0),
        });
        auto&& out = r.insert(relation::emit { cl0 });
        inl.output() >> join.left();
        inr.output() >> filter.input();
        filter.output() >> join.right();
        join.output() >> out.input();

        apply(r);

        ASSERT_EQ(r.size(), 5);

        auto&& result = next<relation::intermediate::join>(out.input());
        EXPECT_GT(inl.output(), result.left());
        EXPECT_GT(filter.output(), result.right());
        EXPECT_EQ(result.condition(), compare(cl0, cr0));
        EXPECT_GT(inr.output(), filter.input());
        EXPECT_EQ(filter.condition(), compare(varref(cr1), constant(100), comparison_operator::less));
        EXPECT_EQ(result.operator_kind(), kind);
    }
}

TEST_F(rewrite_join_test, join_scan_constant_range_left) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inr.output() >> filter.input();
    filter.output() >> join.left();
    inl.output() >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_GT(filter.output(), result.left());
    EXPECT_GT(inl.output(), result.right());
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_GT(inr.output(), filter.input());
    EXPECT_EQ(filter.condition(), compare(varref(cr1), constant(100), comparison_operator::less));
}

TEST_F(rewrite_join_test, join_scan_constant_prefix) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[2],
            },
    });
    apply(r);

    // only a part of the index keys are available
    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_GT(inl.output(), result.left());
    EXPECT_GT(filter.output(), result.right());
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_GT(inr.output(), filter.input());
    EXPECT_EQ(filter.condition(), compare(varref(cr1), constant(1)));
}

TEST_F(rewrite_join_test, join_scan_constant_range_after_opposite_key) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
                    t1->columns()[1],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    // the leading key depends on the left row
    auto&& result = next<relation::join_scan>(out.input());
    EXPECT_GT(inl.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.lower().keys().size(), 1);
    EXPECT_EQ(result.lower().keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.lower().keys()[0].value(), varref(cl0));
    ASSERT_EQ(result.lower().kind(), relation::endpoint_kind::prefixed_inclusive);

    ASSERT_EQ(result.upper().keys().size(), 2);
    EXPECT_EQ(result.upper().keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.upper().keys()[0].value(), varref(cl0));
    EXPECT_EQ(result.upper().keys()[1].variable(), bindings(t1c1));
    EXPECT_EQ(result.upper().keys()[1].value(), constant(100));
    ASSERT_EQ(result.upper().kind(), relation::endpoint_kind::prefixed_exclusive);
}

TEST_F(rewrite_join_test, constant_key_opposite_index) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    storages.add_index(storage::index { t1, "xr", { t1->columns()[1] }, { t1->columns()[0] } });
    apply(r);

    // the right index is the best, and it must not fall back to the left index
    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_GT(inl.output(), result.left());
    EXPECT_GT(filter.output(), result.right());
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_GT(inr.output(), filter.input());
    EXPECT_EQ(filter.condition(), compare(varref(cr1), constant(1)));
}

TEST_F(rewrite_join_test, join_find_constant_key) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
            },
    });
    apply(r);

    // the all index keys are available, but they are same for every left row
    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_GT(inl.output(), result.left());
    EXPECT_GT(filter.output(), result.right());
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_GT(inr.output(), filter.input());
    EXPECT_EQ(filter.condition(), compare(varref(cr1), constant(1)));
}

TEST_F(rewrite_join_test, single_row_first) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T1.C1 = 1
    // read T1 first, because T1.C1 is unique, whether it is the right or the left input
    storages.add_index(storage::index { t0, "x0", { t0->columns()[0] } });
    storages.add_index(storage::index {
            t1, "x1", { t1->columns()[1] }, {},
            { storage::index_feature::find, storage::index_feature::scan, storage::index_feature::unique },
    });
    for (bool single_is_right : { true, false }) {
        for (bool index_scan : { false, true }) {
            relation::graph_type r;
            auto c0 = bindings.stream_variable("c0");
            auto&& in0 = r.insert(relation::scan {
                    bindings(*i0),
                    {
                            { bindings(t0c0), c0 },
                    },
            });
            auto k0 = bindings.stream_variable("k0");
            auto k1 = bindings.stream_variable("k1");
            auto&& in1 = r.insert(relation::scan {
                    bindings(*i1),
                    {
                            { bindings(t1c0), k0 },
                            { bindings(t1c1), k1 },
                    },
            });
            auto&& filter = r.insert(relation::filter {
                    compare(varref(k1), constant(1)),
            });
            auto&& join = r.insert(relation::intermediate::join {
                    relation::join_kind::inner,
                    compare(varref(c0), varref(k0), index_scan ? comparison_operator::less : comparison_operator::equal),
            });
            auto&& out = r.insert(relation::emit { c0 });
            in1.output() >> filter.input();
            in0.output() >> (single_is_right ? join.left() : join.right());
            filter.output() >> (single_is_right ? join.right() : join.left());
            join.output() >> out.input();

            apply(r);

            ASSERT_EQ(r.size(), 4);
            ASSERT_TRUE(r.contains(in1));
            ASSERT_TRUE(r.contains(filter));
            EXPECT_EQ(filter.condition(), compare(varref(k1), constant(1)));
            if (index_scan) {
                auto&& result = next<relation::join_scan>(filter.output());
                EXPECT_EQ(result.operator_kind(), relation::join_kind::inner);
                ASSERT_EQ(result.upper().keys().size(), 1);
                EXPECT_EQ(result.upper().keys()[0].variable(), bindings(t0c0));
                EXPECT_EQ(result.upper().keys()[0].value(), varref(k0));
                EXPECT_GT(result.output(), out.input());
            } else {
                auto&& result = next<relation::join_find>(filter.output());
                EXPECT_EQ(result.operator_kind(), relation::join_kind::inner);
                ASSERT_EQ(result.keys().size(), 1);
                EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
                EXPECT_EQ(result.keys()[0].value(), varref(k0));
                EXPECT_GT(result.output(), out.input());
            }
        }
    }
}

TEST_F(rewrite_join_test, single_row_first_unavailable) {
    // SELECT * FROM T0 {JOIN, LEFT JOIN, ...} T1 ON T0.C0 = T1.C0 AND T1.C1 = 1
    storages.add_index(storage::index {
            t1, "x1", { t1->columns()[1] }, {},
            { storage::index_feature::find, storage::index_feature::scan, storage::index_feature::unique },
    });
    for (auto kind : {
            relation::join_kind::inner,
            relation::join_kind::left_outer,
            relation::join_kind::semi,
            relation::join_kind::anti,
    }) {
        if (kind == relation::join_kind::inner) {
            // there are no available indices for the left input
            storages.remove_index("x0");
        } else {
            // the left input must be read first even if there is an available index
            storages.add_index(storage::index { t0, "x0", { t0->columns()[0] } }, true);
        }
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto&& inl = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                },
        });
        auto cr0 = bindings.stream_variable("cr0");
        auto cr1 = bindings.stream_variable("cr1");
        auto&& inr = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                        { bindings(t1c1), cr1 },
                },
        });
        auto condition = land(compare(cl0, cr0), compare(varref(cr1), constant(1)));
        auto&& join = r.insert(relation::intermediate::join {
                kind,
                ::takatori::util::clone_unique(condition),
        });
        auto&& out = r.insert(relation::emit { cl0 });
        inl.output() >> join.left();
        inr.output() >> join.right();
        join.output() >> out.input();

        apply(r);

        ASSERT_EQ(r.size(), 4) << kind;
        auto&& result = next<relation::intermediate::join>(out.input());
        EXPECT_GT(inl.output(), result.left()) << kind;
        EXPECT_GT(inr.output(), result.right()) << kind;
        EXPECT_EQ(result.condition(), condition) << kind;
    }
}

TEST_F(rewrite_join_test, single_row_first_unselected_index) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T1.C1 = 1
    // T1 has at most one row by "x1", even if "x0" is better to search T1 by the join condition
    auto xl = storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    storages.add_index(storage::index {
            t1, "x0", { t1->columns()[0] }, { t1->columns()[1] },
            { storage::index_feature::find, storage::index_feature::scan, storage::index_feature::unique },
    });
    storages.add_index(storage::index {
            t1, "x1", { t1->columns()[1] }, {},
            { storage::index_feature::find, storage::index_feature::scan, storage::index_feature::unique },
    });
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(filter.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*xl));
}

TEST_F(rewrite_join_test, equivalent_and_range) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T1.C0 < 100
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr0), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index { t1, "x0", { t1->columns()[0] } });
    apply(r);

    // the equivalent condition must be used even if there is a range condition of the same column
    ASSERT_EQ(r.size(), 3);
    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());
    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));
    // the range condition is still evaluated
    ASSERT_TRUE(result.condition());
    EXPECT_EQ(*result.condition(), compare(varref(cr0), constant(100), comparison_operator::less));
}

TEST_F(rewrite_join_test, narrowed_input_first) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE {T0, T1}.C0 < 100
    auto xl = storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    auto xr = storages.add_index(storage::index { t1, "xr", { t1->columns()[0] } });
    for (bool left_is_narrowed : { false, true }) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto&& inl = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                },
        });
        auto cr0 = bindings.stream_variable("cr0");
        auto&& inr = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                },
        });
        auto&& filter = r.insert(relation::filter {
                compare(varref(left_is_narrowed ? cl0 : cr0), constant(100), comparison_operator::less),
        });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(cl0, cr0),
        });
        auto&& out = r.insert(relation::emit { cl0, cr0 });
        (left_is_narrowed ? inl : inr).output() >> filter.input();
        filter.output() >> (left_is_narrowed ? join.left() : join.right());
        (left_is_narrowed ? inr : inl).output() >> (left_is_narrowed ? join.right() : join.left());
        join.output() >> out.input();

        apply(r);

        // both indices are available to search by C0, and then we read the narrowed input first
        auto&& result = next<relation::join_find>(out.input());
        EXPECT_GT(filter.output(), result.left());
        EXPECT_EQ(result.source(), left_is_narrowed ? bindings(*xr) : bindings(*xl));
    }
}

TEST_F(rewrite_join_test, narrowed_input_first_unique) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T1.C0 < 100
    // T1.C0 is unique but T0.C0 is not, and then we still read T1 first instead of the whole T0
    auto xl = storages.add_index(storage::index { t0, "xl", { t0->columns()[0], t0->columns()[1] } });
    storages.add_index(storage::index {
            t1, "xr", { t1->columns()[0] }, {},
            { storage::index_feature::find, storage::index_feature::scan, storage::index_feature::unique },
    });
    for (bool narrowed_is_right : { true, false }) {
        relation::graph_type r;
        auto c0 = bindings.stream_variable("c0");
        auto&& in0 = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), c0 },
                },
        });
        auto k0 = bindings.stream_variable("k0");
        auto&& in1 = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), k0 },
                },
        });
        auto&& filter = r.insert(relation::filter {
                compare(varref(k0), constant(100), comparison_operator::less),
        });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(c0, k0),
        });
        auto&& out = r.insert(relation::emit { c0 });
        in1.output() >> filter.input();
        in0.output() >> (narrowed_is_right ? join.left() : join.right());
        filter.output() >> (narrowed_is_right ? join.right() : join.left());
        join.output() >> out.input();

        apply(r);

        auto&& result = next<relation::join_scan>(out.input());
        EXPECT_GT(filter.output(), result.left());
        EXPECT_EQ(result.source(), bindings(*xl));
    }
}

TEST_F(rewrite_join_test, narrowed_input_first_outer) {
    // SELECT * FROM T0 LEFT JOIN T1 ON T0.C0 = T1.C0 AND T1.C0 < 100
    // the left input must be read first even if only the right input is narrowed
    storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    auto xr = storages.add_index(storage::index { t1, "xr", { t1->columns()[0] } });
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr0), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_EQ(result.operator_kind(), relation::join_kind::left_outer);
    EXPECT_GT(inl.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*xr));
}

TEST_F(rewrite_join_test, narrowed_both) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T0.C0 < 100 AND T1.C0 < 100
    // both inputs are narrowed, so that it does not affect the order of the inputs
    storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    auto xr = storages.add_index(storage::index { t1, "xr", { t1->columns()[0] } });
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& fl = r.insert(relation::filter {
            compare(varref(cl0), constant(100), comparison_operator::less),
    });
    auto&& fr = r.insert(relation::filter {
            compare(varref(cr0), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> fl.input();
    inr.output() >> fr.input();
    fl.output() >> join.left();
    fr.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(fl.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*xr));
}

TEST_F(rewrite_join_test, narrowed_input_with_other_conditions) {
    using ::takatori::util::clone_unique;
    using index_feature = storage::index_feature;
    using index_def = std::vector<std::size_t>;
    using variable = descriptor::variable;
    using filter_def = std::function<std::unique_ptr<scalar::expression>(variable const& c0, variable const& c1)>;
    struct test_case {
        char const* label;
        std::vector<index_def> t0_indices; // unique
        std::vector<index_def> t1_indices; // unique
        filter_def t1_filter;
        bool t0_first;
    };
    auto c0_range = [](variable const& c0, variable const&) -> std::unique_ptr<scalar::expression> {
        return clone_unique(compare(varref(c0), constant(100), comparison_operator::less));
    };
    auto c0_range_c1_point = [](variable const& c0, variable const& c1) -> std::unique_ptr<scalar::expression> {
        return clone_unique(land(
                compare(varref(c0), constant(100), comparison_operator::less),
                compare(varref(c1), constant(1))));
    };
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T0.C1 = 1 AND <t1_filter>
    std::vector<test_case> const cases {
            // T1.C0 is available to scan the range because T1.C1 is a constant
            { "constant prefix", { index_def { 0 } }, { index_def { 1, 0 } }, c0_range_c1_point, false },
            // T0 has at most one row, in any order of the indices
            { "single row 1", { index_def { 0 }, index_def { 1 } }, { index_def { 0 } }, c0_range, true },
            { "single row 2", { index_def { 1 }, index_def { 0 } }, { index_def { 0 } }, c0_range, true },
            // T0.C0 is not available to search, and T0 may have two or more rows
            { "no join key", { index_def { 1, 2 } }, { index_def { 0 } }, c0_range, true },
    };
    for (auto&& c : cases) {
        for (bool t0_is_left : { true, false }) {
            SCOPED_TRACE(std::string { c.label } + (t0_is_left ? " (T0, T1)" : " (T1, T0)"));
            std::vector<std::string> names {};
            auto add_indices = [&](std::shared_ptr<storage::table> const& table, std::vector<index_def> const& indices) {
                for (auto&& columns : indices) {
                    auto&& name = names.emplace_back("x" + std::to_string(names.size()));
                    std::vector<storage::index::key> keys {};
                    for (auto position : columns) {
                        keys.emplace_back(table->columns()[position]);
                    }
                    storages.add_index(storage::index {
                            table, name, std::move(keys), {},
                            { index_feature::find, index_feature::scan, index_feature::unique },
                    });
                }
            };
            add_indices(t0, c.t0_indices);
            add_indices(t1, c.t1_indices);

            relation::graph_type r;
            auto c0 = bindings.stream_variable("c0");
            auto c1 = bindings.stream_variable("c1");
            auto&& in0 = r.insert(relation::scan {
                    bindings(*i0),
                    {
                            { bindings(t0c0), c0 },
                            { bindings(t0c1), c1 },
                    },
            });
            auto k0 = bindings.stream_variable("k0");
            auto k1 = bindings.stream_variable("k1");
            auto&& in1 = r.insert(relation::scan {
                    bindings(*i1),
                    {
                            { bindings(t1c0), k0 },
                            { bindings(t1c1), k1 },
                    },
            });
            auto&& f0 = r.insert(relation::filter { compare(varref(c1), constant(1)) });
            auto&& f1 = r.insert(relation::filter { c.t1_filter(k0, k1) });
            auto&& join = r.insert(relation::intermediate::join {
                    relation::join_kind::inner,
                    compare(c0, k0),
            });
            auto&& out = r.insert(relation::emit { c0, k0 });
            in0.output() >> f0.input();
            in1.output() >> f1.input();
            f0.output() >> (t0_is_left ? join.left() : join.right());
            f1.output() >> (t0_is_left ? join.right() : join.left());
            join.output() >> out.input();

            apply(r);

            ASSERT_TRUE(out.input().opposite());
            auto&& result = out.input().opposite()->owner();
            ASSERT_EQ(result.kind(), relation::join_find::tag);
            auto&& find = ::takatori::util::unsafe_downcast<relation::join_find>(result);
            // uses the index of the opposite input
            EXPECT_EQ(binding::extract<storage::index>(find.source()).table(), c.t0_first ? *t1 : *t0);

            for (auto&& name : names) {
                storages.remove_index(name);
            }
        }
    }
}

TEST_F(rewrite_join_test, narrowed_by_opposite) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 AND T1.C0 < T0.C1
    // the range is not available without T0, so that this does not affect the order of the inputs
    storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    auto xr = storages.add_index(storage::index { t1, "xr", { t1->columns()[0] } });
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            land(
                    compare(cl0, cr0),
                    compare(cr0, cl1, comparison_operator::less)),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*xr));
}

TEST_F(rewrite_join_test, narrowed_by_itself_and_opposite) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 AND T1.C0 < T0.C1 WHERE T1.C0 < 100
    // T1 is narrowed by its own range, even if there is another range with T0
    auto xl = storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    storages.add_index(storage::index { t1, "xr", { t1->columns()[0] } });
    for (bool own_is_first : { true, false }) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto cl1 = bindings.stream_variable("cl1");
        auto&& inl = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                        { bindings(t0c1), cl1 },
                },
        });
        auto cr0 = bindings.stream_variable("cr0");
        auto&& inr = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                },
        });
        auto own = compare(varref(cr0), constant(100), comparison_operator::less);
        auto opposite = compare(cr0, cl1, comparison_operator::less);
        auto&& filter = r.insert(relation::filter { ::takatori::util::clone_unique(own) });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                own_is_first
                        ? land(compare(cl0, cr0), std::move(opposite))
                        : land(std::move(opposite), compare(cl0, cr0)),
        });
        auto&& out = r.insert(relation::emit { cl0 });
        inl.output() >> join.left();
        inr.output() >> filter.input();
        filter.output() >> join.right();
        join.output() >> out.input();

        apply(r);

        auto&& result = next<relation::join_find>(out.input());
        EXPECT_GT(filter.output(), result.left());
        EXPECT_EQ(result.source(), bindings(*xl));
    }
}

TEST_F(rewrite_join_test, narrowed_on_unselected_index) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 AND T0.C1 = T1.C1 WHERE T1.C0 < 100
    // the best index of T1 is on C1, but T1 is still narrowed by the range on C0
    auto xl = storages.add_index(storage::index { t0, "xl", { t0->columns()[0], t0->columns()[1] } });
    storages.add_index(storage::index { t1, "xr0", { t1->columns()[0], t1->columns()[2] } });
    storages.add_index(storage::index {
            t1, "xr1", { t1->columns()[1] }, {},
            { storage::index_feature::find, storage::index_feature::scan, storage::index_feature::unique },
    });
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr0), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            land(compare(cl0, cr0), compare(cl1, cr1)),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(filter.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*xl));
}

TEST_F(rewrite_join_test, narrowed_by_other_column) {
    // SELECT * FROM T0 JOIN T1 ON T0.C0 = T1.C0 WHERE T1.C1 < 100
    // the range is not on the column to join, so that this does not affect the order of the inputs
    storages.add_index(storage::index { t0, "xl", { t0->columns()[0] } });
    auto xr = storages.add_index(storage::index { t1, "xr", { t1->columns()[0] }, { t1->columns()[1] } });
    storages.add_index(storage::index { t1, "xs", { t1->columns()[1] }, { t1->columns()[0] } });
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(100), comparison_operator::less),
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0 });
    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    apply(r);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());
    EXPECT_EQ(result.source(), bindings(*xr));
}

TEST_F(rewrite_join_test, join_scan_suppressed) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            land(compare(constant(0), varref(cr0), comparison_operator::less),
                    compare(cr0, cl0, comparison_operator::less_equal)),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply_custom(r, false);

    ASSERT_EQ(r.size(), 4);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.condition(), land(compare(constant(0), varref(cr0), comparison_operator::less),
            compare(cr0, cl0, comparison_operator::less_equal)));
}

TEST_F(rewrite_join_test, indirect_rest) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);

    auto&& result = next<relation::join_find>(out.input());
    EXPECT_GT(inl.output(), result.left());

    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t1c1));
    EXPECT_EQ(result.columns()[0].destination(), cr0);
    EXPECT_EQ(result.columns()[1].destination(), cr1);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t1c0));
    EXPECT_EQ(result.keys()[0].value(), varref(cl0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);

    EXPECT_EQ(result.condition(), compare(varref(cr1), constant(1)));
}

TEST_F(rewrite_join_test, right_cross_indirect) {
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto&& filter = r.insert(relation::filter {
            compare(varref(cr1), constant(1)),
    });

    inl.output() >> join.left();
    inr.output() >> filter.input();
    filter.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[1],
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.condition(), nullptr);
}

TEST_F(rewrite_join_test, fix_heap_reuse) {
    auto t_c = storages.add_table({
            "customer",
            {
                    { "c_id", t::int4()} ,
                    { "c_w_id", t::int4() },
                    { "c_d_id", t::int4() },
                    { "c_x", t::int4() },
            },
    });
    auto t_w = storages.add_table({
            "warehouse",
            {
                    { "w_id", t::int4()} ,
                    { "w_x", t::int4()} ,
            },
    });
    auto i_c = storages.add_index({
            t_c,
            "customer_primary",
            {
                    t_c->columns()[0],
                    t_c->columns()[1],
                    t_c->columns()[2],
            },
            {},
            {
                    ::yugawara::storage::index_feature::find,
                    ::yugawara::storage::index_feature::scan,
                    ::yugawara::storage::index_feature::unique,
                    ::yugawara::storage::index_feature::primary,
            },
    });
    auto i_w = storages.add_index({
            t_w,
            "warehouse_primary",
            {
                    t_w->columns()[0],
            },
            {},
            {
                    ::yugawara::storage::index_feature::find,
                    ::yugawara::storage::index_feature::scan,
                    ::yugawara::storage::index_feature::unique,
                    ::yugawara::storage::index_feature::primary,
            },
    });

    /*
    "SELECT w_x, c_x FROM warehouse, customer "
    "WHERE w_id = :w_id "
    "AND c_w_id = w_id AND "
    "c_d_id = :c_d_id AND "
    "c_id = :c_id "
    */
    relation::graph_type r;

    auto w_id = bindings.stream_variable("w_id");
    auto w_x = bindings.stream_variable("w_x");
    auto&& inl = r.insert(relation::scan {
            bindings(*i_w),
            {
                    { bindings(t_w->columns()[0]), w_id },
                    { bindings(t_w->columns()[1]), w_x },
            },
    });

    auto c_id = bindings.stream_variable("c_id");
    auto c_w_id = bindings.stream_variable("c_w_id");
    auto c_d_id = bindings.stream_variable("c_d_id");
    auto c_x = bindings.stream_variable("c_x");
    auto&& inr = r.insert(relation::scan {
            bindings(*i_c),
            {
                    { bindings(t_c->columns()[0]), c_id },
                    { bindings(t_c->columns()[1]), c_w_id },
                    { bindings(t_c->columns()[2]), c_d_id },
                    { bindings(t_c->columns()[3]), c_x },
            },
    });

    /*
    "SELECT w_x, c_x FROM warehouse, customer "
    "WHERE w_id = :w_id "
    "AND c_w_id = w_id AND "
    "c_d_id = :c_d_id AND "
    "c_id = :c_id "
    */

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });

    auto&& filter = r.insert(relation::filter {
            land(
                    compare(varref(w_id), constant(1)),
                    land(
                            compare(varref(c_w_id), varref(w_id)),
                            land(
                                    compare(varref(c_d_id), constant(2)),
                                    compare(varref(c_id), constant(3))))),
    });

    auto&& out = r.insert(relation::emit { w_x, c_x });

    inl.output() >> join.left();
    inr.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    apply(r);
}

TEST_F(rewrite_join_test, fence) {
    /*
     * scan:inl ------------\
     *                       join - emit
     * scan:inr - fence:f --/
     * =>
     * (no changes: join must not be combined with the scan over the fence)
     */
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& f = r.insert(extension::relation::fence { 7, 0 });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });

    auto&& out = r.insert(relation::emit { cl0, cr0 });
    inl.output() >> join.left();
    inr.output() >> f.input();
    f.output() >> join.right();
    join.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    (void) x0;
    apply(r);

    ASSERT_EQ(r.size(), 5);

    auto&& result = next<relation::intermediate::join>(out.input());
    EXPECT_EQ(result.condition(), compare(cl0, cr0));
    EXPECT_GT(inl.output(), result.left());
    EXPECT_GT(f.output(), result.right());
    EXPECT_GT(inr.output(), f.input());
}


TEST_F(rewrite_join_test, indirect_rest_many_filters) {
    // the depth of condition must not be proportional to the number of filters
    constexpr int count = 100;
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto&& inl = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto&& inr = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(cl0, cr0),
    });
    auto&& out = r.insert(relation::emit { cl0, cr0 });

    auto term = [&](int index) {
        return compare(varref(cr1), constant(index), comparison_operator::not_equal);
    };
    auto* upstream = std::addressof(inr.output());
    for (int i = 0; i < count; ++i) {
        auto&& filter = r.insert(relation::filter { term(i) });
        *upstream >> filter.input();
        upstream = std::addressof(filter.output());
    }
    inl.output() >> join.left();
    *upstream >> join.right();
    join.output() >> out.input();

    storages.add_index(storage::index {
            t1,
            "x0",
            {
                    t1->columns()[0],
            },
    });
    apply(r);

    ASSERT_EQ(r.size(), 3);
    auto&& result = next<relation::join_find>(out.input());
    ASSERT_TRUE(result.condition());

    auto terms = connected_terms(*result.condition(), scalar::binary_operator::conditional_and);
    ASSERT_EQ(terms.size(), count);
    for (int i = 0; i < count; ++i) {
        // NOTE: the order of filters is not a contract
        EXPECT_TRUE(std::any_of(terms.begin(), terms.end(), [&](auto const* expr) { return *expr == term(i); })) << i;
    }
    // NOTE: just a loose limit, which is much less than the number of terms
    EXPECT_LE(depth_of(*result.condition(), scalar::binary_operator::conditional_and), 20);
}

class rewrite_join_hint_test : public rewrite_join_test {
protected:
    using join_hint = relation::intermediate::join_hint;
    using join_hint_kind = relation::intermediate::join_hint_kind;

    std::shared_ptr<storage::index> add_index(
            std::shared_ptr<storage::table> const& table,
            std::string_view name,
            storage::column const& key,
            storage::index_feature_set features = { storage::index_feature::find, storage::index_feature::scan }) {
        return storages.add_index(storage::index { table, name, { key }, {}, features });
    }

    static constexpr storage::index_feature_set primary {
            storage::index_feature::find,
            storage::index_feature::scan,
            storage::index_feature::unique,
            storage::index_feature::primary,
    };

    // SELECT * FROM T0 <kind> JOIN T1 ON T0.C0 = T1.C0 AND T0.C1 = T1.C1 [AND T1.C2 = 1]
    // and returns the source of join_{find,scan}, or empty if the join is not rewritten
    std::optional<descriptor::relation> run(
            std::optional<join_hint> hint,
            relation::join_kind kind = relation::join_kind::inner,
            bool constant_condition = false) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto cl1 = bindings.stream_variable("cl1");
        auto cr0 = bindings.stream_variable("cr0");
        auto cr1 = bindings.stream_variable("cr1");
        auto cr2 = bindings.stream_variable("cr2");
        auto&& inl = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                        { bindings(t0c1), cl1 },
                },
        });
        auto&& inr = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                        { bindings(t1c1), cr1 },
                        { bindings(t1c2), cr2 },
                },
        });
        std::unique_ptr<scalar::expression> condition = ::takatori::util::clone_unique(land(compare(cl0, cr0), compare(cl1, cr1)));
        if (constant_condition) {
            condition = ::takatori::util::clone_unique(land(std::move(*condition), compare(varref(cr2), constant(1))));
        }
        auto&& join = r.insert(relation::intermediate::join { kind, std::move(condition) });
        join.hint() = std::move(hint);
        bool right_only = kind == relation::join_kind::semi || kind == relation::join_kind::anti;
        auto&& out = right_only
                ? r.insert(relation::emit { cl0 })
                : r.insert(relation::emit { cl0, cr0 });
        inl.output() >> join.left();
        inr.output() >> join.right();
        join.output() >> out.input();

        apply(r);

        auto&& result = out.input().opposite()->owner();
        if (result.kind() == relation::join_find::tag) {
            return downcast<relation::join_find>(result).source();
        }
        if (result.kind() == relation::join_scan::tag) {
            return downcast<relation::join_scan>(result).source();
        }
        return {};
    }
};

TEST_F(rewrite_join_hint_test, shuffle_join) {
    auto x = add_index(t1, "x", t1c0);
    EXPECT_EQ(run({}), bindings(*x));
    EXPECT_FALSE(run(join_hint { join_hint_kind::shuffle_join }));
}

TEST_F(rewrite_join_hint_test, index_join_right) {
    auto l = add_index(t0, "l", t0c0, primary);
    auto x = add_index(t1, "x", t1c0);
    // the left index is better, but the hint requires the right one
    EXPECT_EQ(run({}), bindings(*l));
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join }), bindings(*x));
}

TEST_F(rewrite_join_hint_test, index_join_primary) {
    auto p = add_index(t1, "p", t1c0, {
            storage::index_feature::find,
            storage::index_feature::scan,
            storage::index_feature::primary,
    });
    auto x = add_index(t1, "x", t1c1, {
            storage::index_feature::find,
            storage::index_feature::scan,
            storage::index_feature::unique,
    });
    // the secondary index is better, but the hint requires the primary one
    EXPECT_EQ(run({}), bindings(*x));
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join, join_hint::primary_index_t {} }), bindings(*p));
}

TEST_F(rewrite_join_hint_test, index_join_primary_unavailable) {
    auto p = add_index(t1, "p", t1c2, primary);
    auto x = add_index(t1, "x", t1c1);
    // the primary index has no terms
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join, join_hint::primary_index_t {} }), run({}));
}

TEST_F(rewrite_join_hint_test, index_join_name) {
    auto p = add_index(t1, "p", t1c0, primary);
    auto x = add_index(t1, "x", t1c1);
    EXPECT_EQ(run({}), bindings(*p));
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join, bindings(*p) }), bindings(*p));
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join, bindings(*x) }), bindings(*x));
}

TEST_F(rewrite_join_hint_test, index_join_name_opposite) {
    auto l = add_index(t0, "l", t0c0);
    auto x = add_index(t1, "x", t1c0, primary);
    // the index is not for the right table
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join, bindings(*l) }), run({}));
}

TEST_F(rewrite_join_hint_test, index_join_not_index) {
    auto x = add_index(t1, "x", t1c0);
    ::takatori::plan::forward exchange {};
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join, bindings(exchange) }), run({}));
}

TEST_F(rewrite_join_hint_test, index_join_constant) {
    auto p = add_index(t1, "p", t1c2, primary);
    auto x = add_index(t1, "x", t1c1);
    // the index "p" always reads the same row for each left row
    EXPECT_EQ(run(join_hint { join_hint_kind::index_join }, relation::join_kind::inner, true), bindings(*x));
}

TEST_F(rewrite_join_hint_test, index_join_kind) {
    auto l = add_index(t0, "l", t0c0, primary);
    auto x = add_index(t1, "x", t1c0);
    join_hint hint { join_hint_kind::index_join };
    EXPECT_EQ(run(hint, relation::join_kind::left_outer), bindings(*x));
    EXPECT_EQ(run(hint, relation::join_kind::semi), bindings(*x));
    EXPECT_EQ(run(hint, relation::join_kind::anti), bindings(*x));
    EXPECT_EQ(run(hint, relation::join_kind::full_outer), run({}, relation::join_kind::full_outer));
}

TEST_F(rewrite_join_hint_test, index_join_no_index) {
    EXPECT_FALSE(run(join_hint { join_hint_kind::index_join }));
}

} // namespace yugawara::analyzer::details
