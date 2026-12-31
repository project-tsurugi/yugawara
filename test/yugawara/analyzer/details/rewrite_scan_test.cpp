#include <yugawara/analyzer/details/rewrite_scan.h>

#include <gtest/gtest.h>

#include <takatori/relation/graph.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/find.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/emit.h>

#include <yugawara/binding/factory.h>
#include <yugawara/extension/relation/fence.h>
#include <yugawara/storage/configurable_provider.h>

#include <yugawara/analyzer/parametric_index_estimator.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using ::takatori::scalar::comparison_operator;

class rewrite_scan_test: public ::testing::Test {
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

    std::shared_ptr<storage::index> i0 = storages.add_index(
            {
                    t0,
                    "I0",
            });

    void apply(relation::graph_type& graph) {
        parametric_index_estimator estimator {};
        index_selection_parameters parameters {};
        rewrite_scan(graph, estimator, parameters, { true, true, true, true }, {});
    }
};

template<class T, class U = T>
static bool eq(::takatori::util::sequence_view<T const> actual, std::initializer_list<U const> expect) {
    return std::equal(actual.begin(), actual.end(), expect.begin(), expect.end());
}

TEST_F(rewrite_scan_test, stay) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(0)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    apply(r);

    auto&& result = next<relation::scan>(f0.input());
    EXPECT_EQ(result.source(), bindings(*i0));
}

TEST_F(rewrite_scan_test, point) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(0)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    auto&& result = next<relation::find>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), c0);
    EXPECT_EQ(result.columns()[1].destination(), c1);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), constant(0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::ternary);
}

TEST_F(rewrite_scan_test, point_is_not_distinct_from) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(0), comparison_operator::is_not_distinct_from),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    auto&& result = next<relation::find>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), c0);
    EXPECT_EQ(result.columns()[1].destination(), c1);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), constant(0));
    EXPECT_EQ(result.keys()[0].semantics(), semantics::binary);
}

TEST_F(rewrite_scan_test, range) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            land(
                    compare(constant(0), varref(c0), comparison_operator::less_equal),
                    compare(varref(c0), constant(100), comparison_operator::less)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    apply(r);

    auto&& result = next<relation::scan>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), c0);
    EXPECT_EQ(result.columns()[1].destination(), c1);

    EXPECT_EQ(result.lower().kind(), relation::endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(result.lower().keys().size(), 1);
    EXPECT_EQ(result.lower().keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.lower().keys()[0].value(), constant(0));

    EXPECT_EQ(result.upper().kind(), relation::endpoint_kind::prefixed_exclusive);
    ASSERT_EQ(result.upper().keys().size(), 1);
    EXPECT_EQ(result.upper().keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.upper().keys()[0].value(), constant(100));
}

TEST_F(rewrite_scan_test, equivalent_and_range) {
    // SELECT * FROM T0 WHERE C0 = 1 AND C0 < 100 AND C1 = 2
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(1)),
    });
    auto&& f1 = r.insert(relation::filter {
            compare(varref(c0), constant(100), comparison_operator::less),
    });
    auto&& f2 = r.insert(relation::filter {
            compare(varref(c1), constant(2)),
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> f0.input();
    f0.output() >> f1.input();
    f1.output() >> f2.input();
    f2.output() >> out.input();

    auto x0 = storages.add_index(storage::index { t0, "x0", { t0->columns()[0], t0->columns()[1] } });
    apply(r);

    // the range condition does not prevent using the equivalent conditions
    auto&& result = next<relation::find>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));
    ASSERT_EQ(result.keys().size(), 2);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), constant(1));
    EXPECT_EQ(result.keys()[1].variable(), bindings(t0c1));
    EXPECT_EQ(result.keys()[1].value(), constant(2));
    // and it is still evaluated
    EXPECT_EQ(f1.condition(), compare(varref(c0), constant(100), comparison_operator::less));
}

TEST_F(rewrite_scan_test, mixed) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            // C0 = 0 AND C1 < 100
            land(
                    compare(varref(c0), constant(0), comparison_operator::equal),
                    compare(varref(c1), constant(100), comparison_operator::less)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
                    t0->columns()[1],
            },
    });
    auto x1 = storages.add_index(storage::index {
            t0,
            "x1",
            {
                    t0->columns()[1],
                    t0->columns()[0],
            },
    });
    apply(r);

    auto&& result = next<relation::scan>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), c0);
    EXPECT_EQ(result.columns()[1].destination(), c1);

    EXPECT_EQ(result.lower().kind(), relation::endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(result.lower().keys().size(), 1);
    EXPECT_EQ(result.lower().keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.lower().keys()[0].value(), constant(0));
    EXPECT_EQ(result.lower().keys()[0].semantics(), semantics::ternary);

    EXPECT_EQ(result.upper().kind(), relation::endpoint_kind::prefixed_exclusive);
    ASSERT_EQ(result.upper().keys().size(), 2);
    EXPECT_EQ(result.upper().keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.upper().keys()[0].value(), constant(0));
    EXPECT_EQ(result.upper().keys()[0].semantics(), semantics::ternary);
    EXPECT_EQ(result.upper().keys()[1].variable(), bindings(t0c1));
    EXPECT_EQ(result.upper().keys()[1].value(), constant(100));
    EXPECT_EQ(result.upper().keys()[1].semantics(), semantics::ternary);
}

TEST_F(rewrite_scan_test, mixed_is_not_distinct_from) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            // C0 = 0 AND C1 < 100
            land(
                    compare(varref(c0), constant(0), comparison_operator::is_not_distinct_from),
                    compare(varref(c1), constant(100), comparison_operator::less)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
                    t0->columns()[1],
            },
    });
    auto x1 = storages.add_index(storage::index {
            t0,
            "x1",
            {
                    t0->columns()[1],
                    t0->columns()[0],
            },
    });
    apply(r);

    auto&& result = next<relation::scan>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), c0);
    EXPECT_EQ(result.columns()[1].destination(), c1);

    EXPECT_EQ(result.lower().kind(), relation::endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(result.lower().keys().size(), 1);
    EXPECT_EQ(result.lower().keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.lower().keys()[0].value(), constant(0));
    EXPECT_EQ(result.lower().keys()[0].semantics(), semantics::binary);

    EXPECT_EQ(result.upper().kind(), relation::endpoint_kind::prefixed_exclusive);
    ASSERT_EQ(result.upper().keys().size(), 2);
    EXPECT_EQ(result.upper().keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.upper().keys()[0].value(), constant(0));
    EXPECT_EQ(result.upper().keys()[0].semantics(), semantics::binary);
    EXPECT_EQ(result.upper().keys()[1].variable(), bindings(t0c1));
    EXPECT_EQ(result.upper().keys()[1].value(), constant(100));
    EXPECT_EQ(result.upper().keys()[1].semantics(), semantics::ternary);
}

TEST_F(rewrite_scan_test, unique) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(0)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });

    auto x1 = storages.add_index(storage::index {
            t0,
            "x1",
            {
                    t0->columns()[0],
            },
            {},
            {
                    storage::index_feature::find,
                    storage::index_feature::unique,
            },
    });
    apply(r);

    auto&& result = next<relation::find>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x1));

    ASSERT_EQ(result.columns().size(), 2);
    EXPECT_EQ(result.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(result.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(result.columns()[0].destination(), c0);
    EXPECT_EQ(result.columns()[1].destination(), c1);

    ASSERT_EQ(result.keys().size(), 1);
    EXPECT_EQ(result.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(result.keys()[0].value(), constant(0));
}

TEST_F(rewrite_scan_test, index_only) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });

    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(0)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {},
            {
                    t0->columns()[0],
                    t0->columns()[1],
                    t0->columns()[2],
            }
    });
    apply(r);

    auto&& result = next<relation::scan>(f0.input());
    EXPECT_EQ(result.source(), bindings(*x0));
}

TEST_F(rewrite_scan_test, scores) {
    auto pi = storages.add_index(storage::index {
            t0,
            "pi",
            {
                    t0->columns()[0],
            },
            {},
            {
                    storage::index_feature::primary,
                    storage::index_feature::scan,
                    storage::index_feature::find,
                    storage::index_feature::unique,
            },
    });
    auto si = storages.add_index(storage::index {
            t0,
            "se",
            {
                    t0->columns()[1],
            },
            {},
            {
                    storage::index_feature::scan,
                    storage::index_feature::find,
            },
    });

    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto&& out = r.insert(relation::emit { c0, c1, c2 });

    auto&& f0 = r.insert(relation::filter {
            // C1 > 0 AND C1 < 100
            land(
                    compare(varref(c1), constant(0), comparison_operator::greater),
                    compare(varref(c1), constant(100), comparison_operator::less)),
    });
    in.output() >> f0.input();
    f0.output() >> out.input();
    apply(r);

    auto&& result = next<relation::scan>(f0.input());
    EXPECT_EQ(result.source(), bindings(*si));
}

TEST_F(rewrite_scan_test, fence) {
    /*
     * scan:in - fence:fe - filter:f0 - emit:out
     * =>
     * (the scan must not absorb the filter over the fence)
     */
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
            },
    });
    auto&& fe = r.insert(extension::relation::fence { 7, 0 });
    auto&& out = r.insert(relation::emit { c0 });
    auto&& f0 = r.insert(relation::filter {
            compare(varref(c0), constant(0)),
    });
    in.output() >> fe.input();
    fe.output() >> f0.input();
    f0.output() >> out.input();

    auto x0 = storages.add_index(storage::index {
            t0,
            "x0",
            {
                    t0->columns()[0],
            },
    });
    (void) x0;
    apply(r);

    ASSERT_EQ(r.size(), 4);
    EXPECT_GT(fe.output(), f0.input());
    EXPECT_EQ(f0.condition(), compare(varref(c0), constant(0)));

    auto&& result = next<relation::scan>(fe.input());
    EXPECT_EQ(result.lower().kind(), relation::endpoint_kind::unbound);
    EXPECT_EQ(result.upper().kind(), relation::endpoint_kind::unbound);
}

} // namespace yugawara::analyzer::details
