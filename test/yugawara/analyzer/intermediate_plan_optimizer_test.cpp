#include <yugawara/analyzer/intermediate_plan_optimizer.h>

#include <algorithm>

#include <gtest/gtest.h>

#include <takatori/scalar/binary.h>
#include <takatori/scalar/cast.h>
#include <takatori/scalar/let.h>

#include <takatori/type/decimal.h>
#include <takatori/type/primitive.h>
#include <takatori/type/table.h>

#include <takatori/relation/apply.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/find.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/project.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/join_scan.h>

#include <takatori/relation/intermediate/distinct.h>
#include <takatori/relation/intermediate/escape.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/limit.h>

#include <takatori/util/clonable.h>
#include <takatori/util/downcast.h>

#include <yugawara/binding/factory.h>
#include <yugawara/extension/relation/fence.h>
#include <yugawara/function/declaration.h>
#include <yugawara/storage/configurable_provider.h>
#include <yugawara/variable/declaration.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer {

// import test utils
using namespace ::yugawara::testing;

using ::takatori::scalar::comparison_operator;

using ::takatori::relation::endpoint_kind;

class intermediate_plan_optimizer_test: public ::testing::Test {
protected:
    binding::factory bindings {};

    std::shared_ptr<storage::configurable_provider> storages = std::make_shared<storage::configurable_provider>();

    std::shared_ptr<storage::table> t0 = storages->add_table({
            "T0",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4() },
                    { "C2", t::int4() },
            },
    });
    std::shared_ptr<storage::table> t1 = storages->add_table({
            "T1",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4() },
                    { "C2", t::int4() },
            },
    });
    storage::column const& t0c0 = t0->columns()[0];
    storage::column const& t0c1 = t0->columns()[1];
    storage::column const& t0c2 = t0->columns()[2];
    storage::column const& t1c0 = t1->columns()[0];
    storage::column const& t1c1 = t1->columns()[1];
    storage::column const& t1c2 = t1->columns()[2];

    std::shared_ptr<storage::index> i0 = storages->add_index({ t0, "I0", });
    std::shared_ptr<storage::index> i1 = storages->add_index({ t1, "I1", });

    details::intermediate_plan_optimizer_options options() {
        details::intermediate_plan_optimizer_options result;
        return result;
    }

    relation::scan& add_order_over_apply(relation::graph_type& r) {
        auto c0 = bindings.stream_variable("c0");
        auto c1 = bindings.stream_variable("c1");
        auto x0 = bindings.stream_variable("x0");
        auto&& in = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), c0 },
                        { bindings(t0c1), c1 },
                },
        });
        auto&& tvf = bindings.function({
                function::declaration::minimum_user_function_id + 1,
                "tvf",
                ::takatori::type::table {
                        { "o1", ::takatori::type::int8 {} },
                },
                {
                        ::takatori::type::int8 {},
                },
                {
                        function::function_feature::table_valued_function,
                },
        });
        auto&& apply = r.insert(relation::apply {
                tvf,
                {
                        scalar::variable_reference { c1 },
                },
                {
                        { 0, x0 },
                },
                relation::apply_kind::outer,
        });
        auto&& limit = r.insert(relation::intermediate::limit {
                std::vector<descriptor::variable> {},
                std::vector<relation::intermediate::limit::sort_key> { c0 },
                relation::intermediate::limit::row_slice_type { {}, 3 },
        });
        auto&& out = r.insert(relation::emit { c0, x0 });
        in.output() >> apply.input();
        apply.output() >> limit.input();
        limit.output() >> out.input();
        storages->add_index({
                t0, "x0",
                { t0c0 },
        });
        return in;
    }
};

TEST_F(intermediate_plan_optimizer_test, simple) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 2);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[0].destination(), c0);

    ASSERT_EQ(out.columns().size(), 1);
    EXPECT_EQ(out.columns()[0].source(), c0);
}

TEST_F(intermediate_plan_optimizer_test, remove_variable_aliases) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto a0 = bindings.stream_variable("a0");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    a0,
                    scalar::variable_reference { c0 },
            },
    });
    auto&& out = r.insert(relation::emit { a0 });
    in.output() >> project.input();
    project.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 2);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[0].destination(), c0);

    ASSERT_EQ(out.columns().size(), 1);
    EXPECT_EQ(out.columns()[0].source(), c0);
}

TEST_F(intermediate_plan_optimizer_test, remove_variable_aliases_enable_external_variable_inlining) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto q0 = bindings.external_variable(variable::declaration {
            "q0",
            t::int4 {},
    });
    auto a0 = bindings.stream_variable("a0");
    auto a1 = bindings.stream_variable("a1");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    a0,
                    scalar::variable_reference { c0 },
            },
            relation::project::column {
                    a1,
                    scalar::variable_reference { q0 },
            },
    });
    auto&& out = r.insert(relation::emit { a0, a1 });
    in.output() >> project.input();
    project.output() >> out.input();

    auto opts = options();
    opts.enable_external_variable_inlining() = true;
    intermediate_plan_optimizer optimizer { std::move(opts) };
    optimizer(r);

    ASSERT_EQ(r.size(), 2);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[0].destination(), c0);

    ASSERT_EQ(out.columns().size(), 2);
    EXPECT_EQ(out.columns()[0].source(), c0);
    EXPECT_EQ(out.columns()[1].source(), q0);
}

TEST_F(intermediate_plan_optimizer_test, remove_variable_aliases_disable_external_variable_inlining) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto q0 = bindings.external_variable(variable::declaration {
            "q0",
            t::int4 {},
    });
    auto a0 = bindings.stream_variable("a0");
    auto a1 = bindings.stream_variable("a1");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    a0,
                    scalar::variable_reference { c0 },
            },
            relation::project::column {
                    a1,
                    scalar::variable_reference { q0 },
            },
    });
    auto&& out = r.insert(relation::emit { a0, a1 });
    in.output() >> project.input();
    project.output() >> out.input();

    auto opts = options();
    opts.enable_external_variable_inlining() = false;
    intermediate_plan_optimizer optimizer { std::move(opts) };
    optimizer(r);

    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(project));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[0].destination(), c0);

    ASSERT_EQ(project.columns().size(), 1);
    EXPECT_EQ(project.columns()[0].variable(), a1);
    EXPECT_EQ(project.columns()[0].value(), scalar::variable_reference(q0));

    ASSERT_EQ(out.columns().size(), 2);
    EXPECT_EQ(out.columns()[0].source(), c0);
    EXPECT_EQ(out.columns()[1].source(), a1);
}

TEST_F(intermediate_plan_optimizer_test, remove_redundant_sort_keys) {
    // ORDER BY C0, C1, C0 DESC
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
    auto a0 = bindings.stream_variable("a0");
    auto a1 = bindings.stream_variable("a1");
    auto a2 = bindings.stream_variable("a2");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    a0,
                    scalar::variable_reference { c0 },
            },
            relation::project::column {
                    a1,
                    scalar::variable_reference { c1 },
            },
            relation::project::column {
                    a2,
                    scalar::variable_reference { c0 },
            },
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            {},
            {
                    { a0 },
                    { a1 },
                    { a2, relation::sort_direction::descendant },
            },
    });
    auto&& out = r.insert(relation::emit { c0, c1 });
    in.output() >> project.input();
    project.output() >> limit.input();
    limit.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(limit));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(limit.sort_keys().size(), 2);
    EXPECT_EQ(limit.sort_keys()[0], (relation::intermediate::limit::sort_key { c0 }));
    EXPECT_EQ(limit.sort_keys()[1], (relation::intermediate::limit::sort_key { c1 }));
}

TEST_F(intermediate_plan_optimizer_test, remove_redundant_stream_variables) {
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
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 2);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[0].destination(), c0);

    ASSERT_EQ(out.columns().size(), 1);
    EXPECT_EQ(out.columns()[0].source(), c0);
}

TEST_F(intermediate_plan_optimizer_test, push_down_selections) {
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
    auto&& out = r.insert(relation::emit { c0 });

    auto&& distinct = r.insert(relation::intermediate::distinct {
            { c0, c1 },
    });
    auto&& filter = r.insert(relation::filter {
            compare(c0, c1),
    });

    in.output() >> distinct.input();
    distinct.output() >> filter.input();
    filter.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 4);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));
    ASSERT_TRUE(r.contains(distinct));
    auto&& f = next<relation::filter>(in.output());
    EXPECT_GT(f.output(), distinct.input());
    EXPECT_EQ(f.condition(), compare(c0, c1));
}

TEST_F(intermediate_plan_optimizer_test, enable_filter_combining) {
    for (bool enabled : { false, true }) {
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
        auto&& filter = r.insert(relation::filter {
                land(compare(c0, c1), compare(c1, c2)),
        });
        auto&& out = r.insert(relation::emit { c0 });
        in.output() >> filter.input();
        filter.output() >> out.input();

        auto opts = options();
        EXPECT_FALSE(opts.enable_filter_combining());
        opts.enable_filter_combining() = enabled;
        intermediate_plan_optimizer optimizer { opts };
        optimizer(r);

        auto count = std::count_if(r.begin(), r.end(), [](auto&& e) {
            return e.kind() == relation::filter::tag;
        });
        EXPECT_EQ(count, enabled ? 1 : 2);
    }
}

TEST_F(intermediate_plan_optimizer_test, rewrite_join_operator) {
    // SELECT T0.cl1, T1.cr1
    // FROM T0
    // INNER JOIN T1
    // WHERE 0 < T1.cr0
    //   AND T1.cr0 <= T0.cl0
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto cl2 = bindings.stream_variable("cl2");
    auto&& in_left = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
                    { bindings(t0c2), cl2 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto cr2 = bindings.stream_variable("cr2");
    auto&& in_right = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
                    { bindings(t1c2), cr2 },
            },
    });
    auto&& out = r.insert(relation::emit { cl1, cr1 });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });
    auto&& filter = r.insert(relation::filter {
            land(
                    compare(constant(0), varref(cr0), comparison_operator::less),
                    compare(varref(cr0), varref(cl0), comparison_operator::less_equal)),
    });

    in_left.output() >> join.left();
    in_right.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    storages->add_index(storage::index {
            t1,
            "x1",
            { t1c0 },
    });
    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(in_left));
    ASSERT_TRUE(r.contains(out));

    auto&& j = next<relation::join_scan>(in_left.output());
    EXPECT_GT(j.output(), out.input());

    ASSERT_EQ(j.columns().size(), 2);
    EXPECT_EQ(j.columns()[0].source(), bindings(t1c0));
    EXPECT_EQ(j.columns()[1].source(), bindings(t1c1));
    EXPECT_EQ(j.columns()[0].destination(), cr0);
    EXPECT_EQ(j.columns()[1].destination(), cr1);

    EXPECT_EQ(j.lower().kind(), endpoint_kind::prefixed_exclusive);
    ASSERT_EQ(j.lower().keys().size(), 1);
    ASSERT_EQ(j.lower().keys()[0].variable(), j.columns()[0].source());
    ASSERT_EQ(j.lower().keys()[0].value(), constant(0));

    EXPECT_EQ(j.upper().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(j.upper().keys().size(), 1);
    ASSERT_EQ(j.upper().keys()[0].variable(), j.columns()[0].source());
    ASSERT_EQ(j.upper().keys()[0].value(), varref(cl0));

    EXPECT_EQ(j.condition(), nullptr);
}

TEST_F(intermediate_plan_optimizer_test, rewrite_join_condition) {
    // SELECT T0.cl1, T1.cr1
    // FROM T0
    // INNER JOIN T1
    // WHERE T0.cl0 = T1.cr0
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto cl2 = bindings.stream_variable("cl2");
    auto&& in_left = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
                    { bindings(t0c2), cl2 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto cr2 = bindings.stream_variable("cr2");
    auto&& in_right = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
                    { bindings(t1c2), cr2 },
            },
    });
    auto&& out = r.insert(relation::emit { cl1, cr1 });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });
    auto&& filter = r.insert(relation::filter {
            compare(cl0, cr0),
    });

    in_left.output() >> join.left();
    in_right.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 4);
    ASSERT_TRUE(r.contains(in_left));
    ASSERT_TRUE(r.contains(in_right));
    ASSERT_TRUE(r.contains(join));
    ASSERT_TRUE(r.contains(out));
    EXPECT_GT(join.output(), out.input());

    EXPECT_EQ(join.lower().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(join.lower().keys().size(), 1);
    ASSERT_EQ(join.lower().keys()[0].variable(), cr0);
    ASSERT_EQ(join.lower().keys()[0].value(), varref(cl0));

    EXPECT_EQ(join.upper().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(join.upper().keys().size(), 1);
    ASSERT_EQ(join.upper().keys()[0].variable(), cr0);
    ASSERT_EQ(join.upper().keys()[0].value(), varref(cl0));

    EXPECT_EQ(join.condition(), nullptr);
}

TEST_F(intermediate_plan_optimizer_test, rewrite_join_suppress_index_join) {
    // SELECT T0.cl1, T1.cr1
    // FROM T0
    // INNER JOIN T1
    // WHERE T0.cl0 = T0.cr0
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto cl2 = bindings.stream_variable("cl2");
    auto&& in_left = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
                    { bindings(t0c2), cl2 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto cr2 = bindings.stream_variable("cr2");
    auto&& in_right = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
                    { bindings(t1c2), cr2 },
            },
    });
    auto&& out = r.insert(relation::emit { cl1, cr1 });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cl0), varref(cr0)),
    });

    in_left.output() >> join.left();
    in_right.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    storages->add_index(storage::index {
            t1,
            "x1",
            { t1c0 },
    });
    intermediate_plan_optimizer optimizer { options() };
    auto&& rf = optimizer.options().runtime_features();
    rf.erase(runtime_feature::index_join);
    optimizer(r);

    ASSERT_EQ(r.size(), 4);
    ASSERT_TRUE(r.contains(in_left));
    ASSERT_TRUE(r.contains(in_right));
    ASSERT_TRUE(r.contains(join));
    ASSERT_TRUE(r.contains(out));

    EXPECT_EQ(join.lower().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(join.lower().keys().size(), 1);
    ASSERT_EQ(join.lower().keys()[0].variable(), cr0);
    ASSERT_EQ(join.lower().keys()[0].value(), varref(cl0));

    EXPECT_EQ(join.upper().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(join.upper().keys().size(), 1);
    ASSERT_EQ(join.upper().keys()[0].variable(), cr0);
    ASSERT_EQ(join.upper().keys()[0].value(), varref(cl0));

    EXPECT_EQ(join.condition(), nullptr);
}

TEST_F(intermediate_plan_optimizer_test, rewrite_join_suppress_broadcast) {
    // SELECT T0.cl1, T1.cr1
    // FROM T0
    // INNER JOIN T1
    // WHERE T0.cl0 = T1.cr0
    // AND T0.cl1 < T1.cr1
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto cl2 = bindings.stream_variable("cl2");
    auto&& in_left = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
                    { bindings(t0c2), cl2 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto cr1 = bindings.stream_variable("cr1");
    auto cr2 = bindings.stream_variable("cr2");
    auto&& in_right = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
                    { bindings(t1c1), cr1 },
                    { bindings(t1c2), cr2 },
            },
    });
    auto&& out = r.insert(relation::emit { cl2, cr2 });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });
    auto&& filter = r.insert(relation::filter {
            land(
                    compare(cl0, cr0),
                    compare(cl1, cr1, comparison_operator::less))
    });

    in_left.output() >> join.left();
    in_right.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    auto&& rf = optimizer.options().runtime_features();
    rf.erase(runtime_feature::broadcast_exchange);
    optimizer(r);

    ASSERT_EQ(r.size(), 4);
    ASSERT_TRUE(r.contains(in_left));
    ASSERT_TRUE(r.contains(in_right));
    ASSERT_TRUE(r.contains(join));
    ASSERT_TRUE(r.contains(out));
    EXPECT_GT(join.output(), out.input());

    EXPECT_EQ(join.lower().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(join.lower().keys().size(), 1);
    ASSERT_EQ(join.lower().keys()[0].variable(), cr0);
    ASSERT_EQ(join.lower().keys()[0].value(), varref(cl0));

    EXPECT_EQ(join.upper().kind(), endpoint_kind::prefixed_inclusive);
    ASSERT_EQ(join.upper().keys().size(), 1);
    ASSERT_EQ(join.upper().keys()[0].variable(), cr0);
    ASSERT_EQ(join.upper().keys()[0].value(), varref(cl0));

    EXPECT_EQ(join.condition(), compare(cl1, cr1, comparison_operator::less));
}

TEST_F(intermediate_plan_optimizer_test, rewrite_join_search_key_restriction) {
    // SELECT T0.C0
    // FROM T0
    // INNER JOIN T1 R0 ON T0.C0 = R0.C0
    // INNER JOIN T1 R1 ON CAST(T0.C0 AS DECIMAL(5, 2)) = R1.C0
    storages->add_index(storage::index { t1, "x1", { t1c0 } });
    for (bool restricted : { false, true }) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto&& in_left = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                },
        });
        // NOTE: these operators only appear in the optimization
        auto ce0 = bindings.stream_variable("ce0");
        auto&& escape = r.insert(relation::intermediate::escape {
                { cl0, ce0 },
        });
        auto&& fence = r.insert(extension::relation::fence { 0, 0 });
        auto cr0 = bindings.stream_variable("cr0");
        auto&& in_r0 = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                },
        });
        auto cr1 = bindings.stream_variable("cr1");
        auto&& in_r1 = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr1 },
                },
        });
        auto&& j0 = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(varref(ce0), varref(cr0)),
        });
        auto&& j1 = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(
                        scalar::cast { t::decimal(5, 2), scalar::cast_loss_policy::ignore, varref(ce0) },
                        varref(cr1)),
        });
        auto&& out = r.insert(relation::emit { ce0 });
        in_left.output() >> escape.input();
        escape.output() >> fence.input();
        fence.output() >> j0.left();
        in_r0.output() >> j0.right();
        j0.output() >> j1.left();
        in_r1.output() >> j1.right();
        j1.output() >> out.input();

        auto opts = options();
        if (restricted) {
            opts.search_key_restriction() = [](auto&&, auto&& value) {
                return value.kind() == ::takatori::type::type_kind::decimal;
            };
        }
        intermediate_plan_optimizer optimizer { opts };
        optimizer(r);

        // only the second join is restricted
        EXPECT_EQ(fence.output().opposite()->owner().kind(), relation::join_find::tag);
        EXPECT_EQ(
                out.input().opposite()->owner().kind(),
                restricted ? relation::intermediate::join::tag : relation::join_find::tag);
        EXPECT_EQ(r.contains(in_r1), restricted);
    }
}

TEST_F(intermediate_plan_optimizer_test, rewrite_scan) {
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
    auto&& out = r.insert(relation::emit { c0 });

    auto&& distinct = r.insert(relation::intermediate::distinct {
            { c0, c1 },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(c0), constant(0)),
    });

    in.output() >> distinct.input();
    distinct.output() >> filter.input();
    filter.output() >> out.input();

    storages->add_index({
            t0, "x0",
            { t0c0 },
    });
    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(out));
    ASSERT_TRUE(r.contains(distinct));
    auto&& find = next<relation::find>(distinct.input());

    ASSERT_EQ(find.columns().size(), 2);
    EXPECT_EQ(find.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(find.columns()[1].source(), bindings(t0c1));
    EXPECT_EQ(find.columns()[0].destination(), c0);
    EXPECT_EQ(find.columns()[1].destination(), c1);

    ASSERT_EQ(find.keys().size(), 1);
    EXPECT_EQ(find.keys()[0].variable(), bindings(t0c0));
    EXPECT_EQ(find.keys()[0].value(), constant(0));
}

TEST_F(intermediate_plan_optimizer_test, rewrite_scan_search_key_restriction) {
    // SELECT C0 FROM T0 WHERE C0 = CAST(1 AS DECIMAL(5, 2))
    storages->add_index(storage::index { t0, "x0", { t0c0 } });
    auto c0 = bindings.stream_variable("c0");
    auto condition = compare(
            varref(c0),
            scalar::cast { t::decimal(5, 2), scalar::cast_loss_policy::ignore, constant(1) });
    for (bool restricted : { false, true }) {
        relation::graph_type r;
        auto&& in = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), c0 },
                },
        });
        auto&& filter = r.insert(relation::filter { ::takatori::util::clone_unique(condition) });
        auto&& out = r.insert(relation::emit { c0 });
        in.output() >> filter.input();
        filter.output() >> out.input();

        auto opts = options();
        if (restricted) {
            opts.search_key_restriction() = [](auto&&, auto&& value) {
                return value.kind() == ::takatori::type::type_kind::decimal;
            };
        }
        intermediate_plan_optimizer optimizer { opts };
        optimizer(r);

        if (restricted) {
            ASSERT_TRUE(r.contains(in));
            EXPECT_FALSE(in.lower());
            EXPECT_FALSE(in.upper());
            auto&& f = next<relation::filter>(in.output());
            EXPECT_EQ(f.condition(), condition);
        } else {
            EXPECT_EQ(out.input().opposite()->owner().kind(), relation::find::tag);
        }
    }
}

TEST_F(intermediate_plan_optimizer_test, rewrite_scan_order_over_apply) {
    /*
     * scan:in - apply - limit[c0, 3] - emit
     * => scan:in[forward] - apply - limit[c0, 3] - emit
     */
    relation::graph_type r;
    auto&& in = add_order_over_apply(r);

    auto opts = options();
    opts.runtime_features().insert(runtime_feature::apply_preserves_order);
    intermediate_plan_optimizer optimizer { std::move(opts) };
    optimizer(r);

    EXPECT_EQ(in.direction(), ::takatori::relation::scan_direction::forward);
}

TEST_F(intermediate_plan_optimizer_test, rewrite_scan_order_over_apply_disabled) {
    /*
     * scan:in - apply - limit[c0, 3] - emit
     * the row order is not traced over apply
     */
    relation::graph_type r;
    auto&& in = add_order_over_apply(r);

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    EXPECT_FALSE(in.direction());
}

TEST_F(intermediate_plan_optimizer_test, push_down_limits) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto x0 = bindings.stream_variable("x0");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    x0,
                    scalar::binary {
                            scalar::binary_operator::add,
                            varref { c0 },
                            constant(1),
                    },
            },
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            relation::intermediate::limit::row_slice_type { {}, 3 },
    });
    auto&& out = r.insert(relation::emit { x0 });
    in.output() >> project.input();
    project.output() >> limit.input();
    limit.output() >> out.input();

    // push down limits regardless of scan_limit
    auto opts = options();
    opts.runtime_features().erase(runtime_feature::scan_limit);
    intermediate_plan_optimizer optimizer { opts };
    optimizer(r);

    ASSERT_EQ(r.size(), 4);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(project));
    ASSERT_TRUE(r.contains(limit));
    ASSERT_TRUE(r.contains(out));

    EXPECT_GT(in.output(), limit.input());
    EXPECT_GT(limit.output(), project.input());
    EXPECT_GT(project.output(), out.input());
}

TEST_F(intermediate_plan_optimizer_test, push_down_limits_over_pushed_down_filter) {
    /*
     * scan:in - project - filter - limit - emit:out
     * =>
     * scan:in - filter:f - limit - project - emit:out
     * the filter is pushed down over the project, and then the limit follows it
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
    auto x0 = bindings.stream_variable("x0");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    x0,
                    scalar::binary {
                            scalar::binary_operator::add,
                            varref { c0 },
                            constant(1),
                    },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(c0), varref(c1), comparison_operator::less),
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            relation::intermediate::limit::row_slice_type { {}, 3 },
    });
    auto&& out = r.insert(relation::emit { x0 });
    in.output() >> project.input();
    project.output() >> filter.input();
    filter.output() >> limit.input();
    limit.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::scan_limit);
    intermediate_plan_optimizer optimizer { opts };
    optimizer(r);

    ASSERT_EQ(r.size(), 5);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(project));
    ASSERT_TRUE(r.contains(limit));
    ASSERT_TRUE(r.contains(out));

    auto&& f = next<relation::filter>(in.output());
    EXPECT_EQ(f.condition(), compare(varref(c0), varref(c1), comparison_operator::less));
    EXPECT_GT(f.output(), limit.input());
    EXPECT_GT(limit.output(), project.input());
    EXPECT_GT(project.output(), out.input());
}

TEST_F(intermediate_plan_optimizer_test, push_down_limits_partial_over_pushed_down_filter) {
    /*
     * scan:in_left -\
     *                join[left_outer] - filter - limit[cl0](3) - emit:out
     * scan:in_right -/
     * =>
     * scan:in_left - filter:f - limit:p[cl0](3) -\
     *                                             join[left_outer] - limit[cl0](3) - emit:out
     * the filter is pushed down to the left input, and then the partial limit is placed on it
     */
    relation::graph_type r;
    auto cl0 = bindings.stream_variable("cl0");
    auto cl1 = bindings.stream_variable("cl1");
    auto&& in_left = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), cl0 },
                    { bindings(t0c1), cl1 },
            },
    });
    auto cr0 = bindings.stream_variable("cr0");
    auto&& in_right = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1c0), cr0 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(cl0), varref(cl1), comparison_operator::less),
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            {},
            { cl0 },
            relation::intermediate::limit::row_slice_type { {}, 3 },
    });
    auto&& out = r.insert(relation::emit { cl0, cr0 });
    in_left.output() >> join.left();
    in_right.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> limit.input();
    limit.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::scan_limit);
    opts.runtime_features().erase(runtime_feature::index_join);
    opts.max_partial_limit_count() = 100;
    intermediate_plan_optimizer optimizer { opts };
    optimizer(r);

    ASSERT_TRUE(r.contains(join));
    ASSERT_TRUE(r.contains(limit));
    auto&& f = next<relation::filter>(in_left.output());
    EXPECT_EQ(f.condition(), compare(varref(cl0), varref(cl1), comparison_operator::less));
    auto&& p = next<relation::intermediate::limit>(f.output());
    EXPECT_GT(p.output(), join.left());
    EXPECT_EQ(p.sort_keys(), (std::vector<relation::intermediate::limit::sort_key> { cl0 }));
    EXPECT_EQ(p.row_slice(), (relation::intermediate::limit::row_slice_type { {}, 3 }));
    EXPECT_GT(join.output(), limit.input());
    EXPECT_GT(limit.output(), out.input());
}

TEST_F(intermediate_plan_optimizer_test, absorb_limits) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            relation::intermediate::limit::row_slice_type { {}, 3 },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> limit.input();
    limit.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    // the limit is absorbed into the scan, and it remains until collect_exchange_steps() removes it
    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(limit));
    ASSERT_TRUE(r.contains(out));
    EXPECT_GT(in.output(), limit.input());
    EXPECT_GT(limit.output(), out.input());
    EXPECT_EQ(in.row_slice(), (relation::scan::row_slice_type { {}, 3 }));
}

TEST_F(intermediate_plan_optimizer_test, absorb_limits_disabled) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            relation::intermediate::limit::row_slice_type { {}, 3 },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> limit.input();
    limit.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::scan_limit);
    intermediate_plan_optimizer optimizer { opts };
    optimizer(r);

    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(in));
    EXPECT_FALSE(in.row_slice());
    EXPECT_FALSE(in.direction());
}

TEST_F(intermediate_plan_optimizer_test, absorb_limits_after_rewrite_scan) {
    // SELECT C0 FROM T0 WHERE C0 > 2 ORDER BY C0 LIMIT 2
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(c0), constant(2), comparison_operator::greater),
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            {},
            {
                    relation::intermediate::limit::sort_key { c0 },
            },
            relation::intermediate::limit::row_slice_type { {}, 2 },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> filter.input();
    filter.output() >> limit.input();
    limit.output() >> out.input();

    storages->add_index({
            t0, "x0",
            { t0c0 },
    });
    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    // the filter is absorbed into the scan range, and then the limit is absorbed into the scan,
    // and the limit remains until collect_exchange_steps() removes it
    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(limit));
    ASSERT_TRUE(r.contains(out));
    EXPECT_GT(limit.output(), out.input());
    auto upstream = limit.input().opposite();
    ASSERT_TRUE(upstream);
    ASSERT_EQ(upstream->owner().kind(), relation::scan::tag);
    auto&& scan = ::takatori::util::unsafe_downcast<relation::scan>(upstream->owner());

    EXPECT_TRUE(scan.lower());
    EXPECT_EQ(scan.row_slice(), (relation::scan::row_slice_type { {}, 2 }));
    EXPECT_EQ(scan.direction(), relation::scan_direction::forward);
}

TEST_F(intermediate_plan_optimizer_test, scan_row_slice_and_direction) {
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
            {},
            {},
            relation::scan_direction::forward,
            relation::scan::row_slice_type { {}, 3 },
    });
    auto a0 = bindings.stream_variable("a0");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    a0,
                    scalar::variable_reference { c0 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(c1), constant(0)),
    });
    auto&& out = r.insert(relation::emit { a0 });

    in.output() >> project.input();
    project.output() >> filter.input();
    filter.output() >> out.input();

    storages->add_index({
            t0, "x1",
            { t0c1 },
    });
    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 3);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));
    auto&& rest = next<relation::filter>(out.input());
    EXPECT_GT(in.output(), rest.input());

    // the scan with row_slice must not be rewritten
    EXPECT_EQ(in.source(), bindings(*i0));
    EXPECT_FALSE(in.lower());
    EXPECT_FALSE(in.upper());
    EXPECT_EQ(in.direction(), relation::scan_direction::forward);
    EXPECT_EQ(in.row_slice(), (relation::scan::row_slice_type { {}, 3 }));

    ASSERT_EQ(in.columns().size(), 2);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[1].source(), bindings(t0c1));
}

TEST_F(intermediate_plan_optimizer_test, scan_direction) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
            {},
            {},
            relation::scan_direction::backward,
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 2);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));

    EXPECT_EQ(in.direction(), relation::scan_direction::backward);
    EXPECT_EQ(in.row_slice(), relation::scan::row_slice_type {});
}

TEST_F(intermediate_plan_optimizer_test, between) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto v0 = bindings.stream_variable("v0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    // WHERE c0 BETWEEN 0 AND 100
    auto&& filter = r.insert(relation::filter {
            scalar::let {
                    scalar::let::declarator { v0, varref(c0) },
                    land(
                            compare(constant(0), varref(v0), comparison_operator::less_equal),
                            compare(varref(v0), constant(100), comparison_operator::less_equal)),
            },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> filter.input();
    filter.output() >> out.input();

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    ASSERT_EQ(r.size(), 4);
    ASSERT_TRUE(r.contains(in));
    ASSERT_TRUE(r.contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(in.columns()[0].destination(), c0);

    ASSERT_EQ(out.columns().size(), 1);
    EXPECT_EQ(out.columns()[0].source(), c0);

    auto&& f1 = next<relation::filter>(in.output());
    auto&& f2 = next<relation::filter>(f1.output());

    if (f1.condition() == compare(constant(0), varref(v0), comparison_operator::less_equal)) {
        EXPECT_EQ(f1.condition(), compare(constant(0), varref(c0), comparison_operator::less_equal));
        EXPECT_EQ(f2.condition(), compare(varref(c0), constant(100), comparison_operator::less_equal));
    } else {
        EXPECT_EQ(f1.condition(), compare(varref(c0), constant(100), comparison_operator::less_equal));
        EXPECT_EQ(f2.condition(), compare(constant(0), varref(c0), comparison_operator::less_equal));
    }
}

TEST_F(intermediate_plan_optimizer_test, fence) {
    /*
     * scan:in - fence:fe - project:project - filter:filter - limit:limit - emit:out
     */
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
    auto&& fe = r.insert(extension::relation::fence { 7, 0 });
    auto a0 = bindings.stream_variable("a0");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    a0,
                    scalar::variable_reference { c0 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(a0), constant(0)),
    });
    auto&& limit = r.insert(relation::intermediate::limit {
            std::vector<descriptor::variable> {},
            std::vector<relation::intermediate::limit::sort_key> {},
            relation::intermediate::limit::row_slice_type { {}, 3 },
    });
    auto&& out = r.insert(relation::emit { a0 });
    in.output() >> fe.input();
    fe.output() >> project.input();
    project.output() >> filter.input();
    filter.output() >> limit.input();
    limit.output() >> out.input();
    storages->add_index({
            t0, "x0",
            { t0c0 },
    });

    intermediate_plan_optimizer optimizer { options() };
    optimizer(r);

    // the fence remains, and the scan is still just before the fence
    ASSERT_TRUE(r.contains(fe));
    ASSERT_TRUE(fe.input().opposite());
    auto&& scan = fe.input().opposite()->owner();
    ASSERT_EQ(scan.kind(), relation::scan::tag);
    auto&& rscan = ::takatori::util::unsafe_downcast<relation::scan>(scan);
    EXPECT_EQ(rscan.lower().kind(), relation::endpoint_kind::unbound);
    EXPECT_EQ(rscan.upper().kind(), relation::endpoint_kind::unbound);
    EXPECT_FALSE(rscan.row_slice());

    // the filter and the limit stay in the downstream of the fence
    bool saw_filter = false;
    bool saw_limit = false;
    for (::takatori::util::optional_ptr current { fe.output().opposite() }; current;) {
        auto&& owner = current->owner();
        if (owner.kind() == relation::filter::tag) {
            saw_filter = true;
            EXPECT_EQ(
                    ::takatori::util::unsafe_downcast<relation::filter>(owner).condition(),
                    compare(varref(c0), constant(0)));
        }
        if (owner.kind() == relation::intermediate::limit::tag) {
            saw_limit = true;
        }
        if (owner.output_ports().empty()) {
            break;
        }
        current = owner.output_ports()[0].opposite();
    }
    EXPECT_TRUE(saw_filter);
    EXPECT_TRUE(saw_limit);
}

TEST_F(intermediate_plan_optimizer_test, enable_optimizer_hints) {
    storages->add_index(storage::index { t1, "x1", { t1c0 } });
    for (bool enabled : { false, true }) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto&& in_left = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), cl0 },
                },
        });
        auto cr0 = bindings.stream_variable("cr0");
        auto&& in_right = r.insert(relation::scan {
                bindings(*i1),
                {
                        { bindings(t1c0), cr0 },
                },
        });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(cl0, cr0),
        });
        join.hint() = relation::intermediate::join_hint { relation::intermediate::join_hint_kind::shuffle_join };
        auto&& out = r.insert(relation::emit { cl0, cr0 });
        in_left.output() >> join.left();
        in_right.output() >> join.right();
        join.output() >> out.input();

        auto opts = options();
        opts.enable_optimizer_hints() = enabled;
        intermediate_plan_optimizer optimizer { opts };
        optimizer(r);

        auto kind = out.input().opposite()->owner().kind();
        EXPECT_EQ(kind, enabled ? relation::intermediate::join::tag : relation::join_find::tag);
    }
}

} // namespace yugawara::analyzer
