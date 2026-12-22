#include <yugawara/analyzer/details/expand_subquery.h>

#include <gtest/gtest.h>

#include <takatori/scalar/immediate.h>
#include <takatori/scalar/unary.h>
#include <takatori/scalar/binary.h>

#include <takatori/relation/graph.h>
#include <takatori/relation/values.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/project.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/buffer.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/limit.h>
#include <takatori/relation/intermediate/escape.h>
#include <takatori/relation/intermediate/distinct.h>

#include <takatori/util/vector_print_support.h>

#include <yugawara/binding/factory.h>

#include <yugawara/extension/scalar/exists.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using ::takatori::util::downcast;
using ::takatori::util::clone_unique;
using ::takatori::util::print_support;

class expand_subquery_exists_test : public ::testing::Test {
protected:
    binding::factory bindings;

    scalar::variable_reference wrap(descriptor::variable variable) {
        return scalar::variable_reference { std::move(variable) };
    }

    descriptor::variable unwrap(scalar::expression const& expr) {
        if (expr.kind() == scalar::variable_reference::tag) {
            auto&& varref = downcast<scalar::variable_reference>(expr);
            return varref.variable();
        }
        throw std::domain_error("expected variable_reference");
    }

    using code_type = intermediate_plan_normalizer_code;
    using diagnostic_type = diagnostic<code_type>;

    bool contains(std::vector<diagnostic_type> const& diagnostics, code_type code) {
        return std::any_of(diagnostics.begin(), diagnostics.end(), [=](diagnostic_type const& diagnostic) {
            return diagnostic.code() == code;
        });
    }
};

TEST_F(expand_subquery_exists_test, filter) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto&& sv = g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv -- filter[g0]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto&& r0 = graph.insert(relation::filter {
            extension::scalar::exists { std::move(g0) },
    });
    auto&& re = graph.insert(relation::emit {
            c1,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     * values:rv[->c1] --\
     *                    join -- filter[T]:r0 -- emit[c1, c2]:re
     * values:sv[->c0] --/
     */
    ASSERT_EQ(graph.size(), 5);
    ASSERT_TRUE(graph.contains(sv));
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& join = next<relation::intermediate::join>(r0.input());
    EXPECT_GT(rv.output(), join.left());
    EXPECT_GT(sv.output(), join.right());

    ASSERT_EQ(sv.columns().size(), 1);
    EXPECT_EQ(sv.columns()[0], c0);

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::semi);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(r0.condition(), boolean(true));

    ASSERT_EQ(re.columns().size(), 1);
    EXPECT_EQ(re.columns()[0].source(), c1);
}

TEST_F(expand_subquery_exists_test, value) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto&& sv = g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv -- project[g0->c2]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::project {
            relation::project::column {
                    extension::scalar::exists { std::move(g0) },
                    c2,
            },
    });
    auto&& re = graph.insert(relation::emit {
            c1,
            c2,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     * values:rv[->c1] -----------------------------\
     *                                               join -- project[x IS T->c2]:r0 -- emit[c1, c2]:re
     * values:sv[->c0] -- project[T->x0] -- limit --/
     *
     */
    ASSERT_EQ(graph.size(), 7);
    ASSERT_TRUE(graph.contains(sv));
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& join = next<relation::intermediate::join>(r0.input());
    EXPECT_GT(rv.output(), join.left());
    auto&& limit = next<relation::intermediate::limit>(join.right());
    auto&& project = next<relation::project>(limit.input());
    EXPECT_GT(sv.output(), project.input());

    ASSERT_EQ(sv.columns().size(), 1);
    EXPECT_EQ(sv.columns()[0], c0);

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::left_outer);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(project.columns().size(), 1);
    EXPECT_EQ(project.columns()[0].value(), boolean(true));
    auto&& x = project.columns()[0].variable();

    EXPECT_EQ(limit.row_slice(), (relation::intermediate::limit::row_slice_type { {}, 1 }));
    ASSERT_EQ(limit.group_keys().size(), 0);
    ASSERT_EQ(limit.sort_keys().size(), 0);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::left_outer);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(r0.columns().size(), 1);
    EXPECT_EQ(r0.columns()[0].value(), (scalar::unary {
            scalar::unary_operator::is_true,
            wrap(x),
    }));
    EXPECT_EQ(r0.columns()[0].variable(), c2);

    ASSERT_EQ(re.columns().size(), 2);
    EXPECT_EQ(re.columns()[0].source(), c1);
    EXPECT_EQ(re.columns()[1].source(), c2);
}

TEST_F(expand_subquery_exists_test, filter_and) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto&& sv = g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv -- filter[g0 & c1>0]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto&& r0 = graph.insert(relation::filter {
            land(
                    extension::scalar::exists { std::move(g0) },
                    compare(wrap(c1), constant(), scalar::comparison_operator::greater))
    });
    auto&& re = graph.insert(relation::emit {
            c1,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     * values:rv[->c1] --\
     *                    join -- filter[T & c1>0]:r0 -- emit[c1, c2]:re
     * values:sv[->c0] --/
     */
    ASSERT_EQ(graph.size(), 5);
    ASSERT_TRUE(graph.contains(sv));
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& join = next<relation::intermediate::join>(r0.input());
    EXPECT_GT(rv.output(), join.left());
    EXPECT_GT(sv.output(), join.right());

    ASSERT_EQ(sv.columns().size(), 1);
    EXPECT_EQ(sv.columns()[0], c0);

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::semi);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(r0.condition(), land(
            boolean(true),
            compare(wrap(c1), constant(), scalar::comparison_operator::greater)));

    ASSERT_EQ(re.columns().size(), 1);
    EXPECT_EQ(re.columns()[0].source(), c1);
}


TEST_F(expand_subquery_exists_test, filter_or) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto&& sv = g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv -- filter[g0 | c1>0]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto&& r0 = graph.insert(relation::filter {
            lor(
                    extension::scalar::exists { std::move(g0) },
                    compare(wrap(c1), constant(), scalar::comparison_operator::greater))
    });
    auto&& re = graph.insert(relation::emit {
            c1,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     * values:rv[->c1] -----------------------------\
     *                                               join -- filter[x IS T | c1>0]:r0 -- emit[c1, c2]:re
     * values:sv[->c0] -- project[T->x0] -- limit --/
     *
     */
    ASSERT_EQ(graph.size(), 7);
    ASSERT_TRUE(graph.contains(sv));
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& join = next<relation::intermediate::join>(r0.input());
    EXPECT_GT(rv.output(), join.left());
    auto&& limit = next<relation::intermediate::limit>(join.right());
    auto&& project = next<relation::project>(limit.input());
    EXPECT_GT(sv.output(), project.input());

    ASSERT_EQ(sv.columns().size(), 1);
    EXPECT_EQ(sv.columns()[0], c0);

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::left_outer);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(project.columns().size(), 1);
    EXPECT_EQ(project.columns()[0].value(), boolean(true));
    auto&& x = project.columns()[0].variable();

    EXPECT_EQ(limit.row_slice(), (relation::intermediate::limit::row_slice_type { {}, 1 }));
    ASSERT_EQ(limit.group_keys().size(), 0);
    ASSERT_EQ(limit.sort_keys().size(), 0);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::left_outer);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(r0.condition(), lor(
            scalar::unary {
                    scalar::unary_operator::is_true,
                    wrap(x),
            },
            compare(wrap(c1), constant(), scalar::comparison_operator::greater)));

    ASSERT_EQ(re.columns().size(), 1);
    EXPECT_EQ(re.columns()[0].source(), c1);
}


TEST_F(expand_subquery_exists_test, filter_not) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto&& sv = g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv -- filter[!g0]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto&& r0 = graph.insert(relation::filter {
            scalar::unary {
                    scalar::unary_operator::conditional_not,
                    extension::scalar::exists { std::move(g0) },
            },
    });
    auto&& re = graph.insert(relation::emit {
            c1,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     * values:rv[->c1] --\
     *                    join -- filter[T]:r0 -- emit[c1, c2]:re
     * values:sv[->c0] --/
     */
    ASSERT_EQ(graph.size(), 5);
    ASSERT_TRUE(graph.contains(sv));
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& join = next<relation::intermediate::join>(r0.input());
    EXPECT_GT(rv.output(), join.left());
    EXPECT_GT(sv.output(), join.right());

    ASSERT_EQ(sv.columns().size(), 1);
    EXPECT_EQ(sv.columns()[0], c0);

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::anti);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(r0.condition(), boolean(true));

    ASSERT_EQ(re.columns().size(), 1);
    EXPECT_EQ(re.columns()[0].source(), c1);
}

TEST_F(expand_subquery_exists_test, value_not) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto&& sv = g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv -- project[!g0->c2]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::project {
            relation::project::column {
                    scalar::unary {
                            scalar::unary_operator::conditional_not,
                            extension::scalar::exists { std::move(g0) },
                    },
                    c2,
            },
    });
    auto&& re = graph.insert(relation::emit {
            c1,
            c2,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     * values:rv[->c1] -----------------------------\
     *                                               join -- project[x IS N->c2]:r0 -- emit[c1, c2]:re
     * values:sv[->c0] -- project[T->x0] -- limit --/
     *
     */
    ASSERT_EQ(graph.size(), 7);
    ASSERT_TRUE(graph.contains(sv));
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& join = next<relation::intermediate::join>(r0.input());
    EXPECT_GT(rv.output(), join.left());
    auto&& limit = next<relation::intermediate::limit>(join.right());
    auto&& project = next<relation::project>(limit.input());
    EXPECT_GT(sv.output(), project.input());

    ASSERT_EQ(sv.columns().size(), 1);
    EXPECT_EQ(sv.columns()[0], c0);

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::left_outer);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(project.columns().size(), 1);
    EXPECT_EQ(project.columns()[0].value(), boolean(true));
    auto&& x = project.columns()[0].variable();

    EXPECT_EQ(limit.row_slice(), (relation::intermediate::limit::row_slice_type { {}, 1 }));
    ASSERT_EQ(limit.group_keys().size(), 0);
    ASSERT_EQ(limit.sort_keys().size(), 0);

    EXPECT_EQ(join.operator_kind(), relation::join_kind::left_outer);
    EXPECT_FALSE(join.condition());

    ASSERT_EQ(r0.columns().size(), 1);
    EXPECT_EQ(r0.columns()[0].value(), (scalar::unary {
            scalar::unary_operator::is_null,
            wrap(x),
    }));
    EXPECT_EQ(r0.columns()[0].variable(), c2);

    ASSERT_EQ(re.columns().size(), 2);
    EXPECT_EQ(re.columns()[0].source(), c1);
    EXPECT_EQ(re.columns()[1].source(), c2);
}

TEST_F(expand_subquery_exists_test, join_condition) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    g0.insert(relation::values {
            {
                    c0,
            },
            {},
    });

    /* outer query: graph
     *   values:rv0 --\
     *                 join[g] -- emit:re
     *   values:rv1 --/
     */
    relation::graph_type graph {};
    auto c2 = bindings.stream_variable("c2");
    auto&& rv1 = graph.insert(relation::values {
            {
                    c2,
            },
            {},
    });
    auto c3 = bindings.stream_variable("c3");
    auto&& rv2 = graph.insert(relation::values {
            {
                    c3,
            },
            {},
    });
    auto&& r0 = graph.insert(relation::intermediate::join {
            // INNER JOIN,
             relation::join_kind::inner,
             // no other conditions
            extension::scalar::exists { std::move(g0) },
    });
    auto&& re = graph.insert(relation::emit {
            c2,
            c3,
    });
    rv1.output() >> r0.left();
    rv2.output() >> r0.right();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    EXPECT_TRUE(contains(diagnostics, code_type::unsupported_scalar_subquery_placement)) << print_support(diagnostics);
}

TEST_F(expand_subquery_exists_test, filter_correlation) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto p0 = bindings.stream_variable("p0");
    g0.insert(relation::values {
            {
                    c0,
            },
            {
                    { varref(p0) },
            },
    });

    /* outer query: graph
     *   values:rv -- filter[g0]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto&& r0 = graph.insert(relation::filter {
            extension::scalar::exists {
                    std::move(g0),
                    {
                            { c1, p0 },
                    },
            },
    });
    auto&& re = graph.insert(relation::emit {
            c1,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    /*
     *                              +-- *1 --+
     *                             /          \
     * values:rv[->c1] -- buffer -+------------+-join -- filter[T]:r0 -- emit[c1, c2]:re
     *
     * *1:
     * ~~ escape[c1->p0]:e0 -- distinct[p0] -- escape[p0->x0]:e1 -- project[x0->c0]:j0 ~~
     */
    ASSERT_EQ(graph.size(), 9);
    ASSERT_TRUE(graph.contains(rv));
    ASSERT_TRUE(graph.contains(r0));
    ASSERT_TRUE(graph.contains(re));
    auto&& buffer = next<relation::buffer>(rv.output());
    ASSERT_EQ(buffer.size(), 2);
    EXPECT_TRUE(buffer.stop_with_primary());
    auto&& join = next<relation::intermediate::join>(buffer.primary_output());
    auto&& e0 = next<relation::intermediate::escape>(buffer.secondary_outputs()[0]);
    auto&& distinct = next<relation::intermediate::distinct>(e0.output());
    auto&& e1 = next<relation::intermediate::escape>(distinct.output());
    auto&& j0 = next<relation::project>(e1.output());
    EXPECT_GT(j0.output(), join.right());

    ASSERT_EQ(rv.columns().size(), 1);
    EXPECT_EQ(rv.columns()[0], c1);

    ASSERT_EQ(e0.mappings().size(), 1);
    EXPECT_EQ(e0.mappings()[0].source(), c1);
    EXPECT_EQ(e0.mappings()[0].destination(), p0);

    ASSERT_EQ(distinct.group_keys().size(), 1);
    EXPECT_EQ(distinct.group_keys()[0], p0);

    ASSERT_EQ(e1.mappings().size(), 1);
    EXPECT_EQ(e1.mappings()[0].source(), p0);
    auto&& x0 = e1.mappings()[0].destination();

    ASSERT_EQ(j0.columns().size(), 1);
    EXPECT_EQ(j0.columns()[0].variable(), c0);
    EXPECT_EQ(j0.columns()[0].value(), varref(x0));

    EXPECT_EQ(join.operator_kind(), relation::join_kind::semi);
    EXPECT_EQ(join.condition(), compare(c1, x0, scalar::comparison_operator::is_not_distinct_from));

    ASSERT_EQ(r0.condition(), boolean(true));

    ASSERT_EQ(re.columns().size(), 1);
    EXPECT_EQ(re.columns()[0].source(), c1);
}

TEST_F(expand_subquery_exists_test, filter_many_correlations) {
    /*
     * inner query: g0
     *   values:sv -*
     * outer query: graph
     *   values:rv -- filter[g0]:r0 -- emit:re
     * => semi join on the individual correlated columns
     * the depth of condition must not be proportional to the number of them
     */
    constexpr std::size_t count = 100;
    std::vector<extension::scalar::exists::parameter_type> mappings {};
    std::vector<relation::values::column> columns {};
    for (std::size_t i = 0; i < count; ++i) {
        auto&& column = columns.emplace_back(bindings.stream_variable("c"));
        mappings.emplace_back(column, bindings.stream_variable("p"));
    }
    relation::graph_type g0 {};
    g0.insert(relation::values {
            {
                    bindings.stream_variable("s"),
            },
            {
                    { varref(mappings.front().destination()) },
            },
    });

    relation::graph_type graph {};
    auto&& rv = graph.insert(relation::values {
            columns,
            {},
    });
    auto&& r0 = graph.insert(relation::filter {
            extension::scalar::exists {
                    std::move(g0),
                    std::move(mappings),
            },
    });
    auto&& re = graph.insert(relation::emit {
            columns.front(),
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_TRUE(diagnostics.empty()) << print_support(diagnostics);

    auto&& buffer = next<relation::buffer>(rv.output());
    ASSERT_EQ(buffer.size(), 2);
    auto&& join = next<relation::intermediate::join>(buffer.primary_output());
    auto&& e0 = next<relation::intermediate::escape>(buffer.secondary_outputs()[0]);
    auto&& distinct = next<relation::intermediate::distinct>(e0.output());
    auto&& e1 = next<relation::intermediate::escape>(distinct.output());
    ASSERT_EQ(e1.mappings().size(), count);

    ASSERT_TRUE(join.condition());
    auto terms = connected_terms(*join.condition(), scalar::binary_operator::conditional_and);
    ASSERT_EQ(terms.size(), count);
    for (std::size_t i = 0; i < count; ++i) {
        EXPECT_EQ(*terms[i], compare(
                columns[i],
                e1.mappings()[i].destination(),
                scalar::comparison_operator::is_not_distinct_from)) << i;
    }
    // NOTE: just a loose limit, which is much less than the number of terms
    EXPECT_LE(depth_of(*join.condition(), scalar::binary_operator::conditional_and), 20);
}

TEST_F(expand_subquery_exists_test, value_correlation) {
    /* inner query: g0
     *   values:sv -*
     */
    relation::graph_type g0 {};
    auto c0 = bindings.stream_variable("c0");
    auto p0 = bindings.stream_variable("p0");
    g0.insert(relation::values {
            {
                    c0,
            },
            {
                    { varref(p0) },
            },
    });

    /* outer query: graph
     *   values:rv -- project[g0->c2]:r0 -- emit:re
     */
    relation::graph_type graph {};
    auto c1 = bindings.stream_variable("c1");
    auto&& rv = graph.insert(relation::values {
            {
                    c1,
            },
            {},
    });
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::project {
            relation::project::column {
                    extension::scalar::exists {
                            std::move(g0),
                            {
                                    { c1, p0 },
                            },
                    },
                    c2,
            },
    });
    auto&& re = graph.insert(relation::emit {
            c1,
            c2,
    });
    rv.output() >> r0.input();
    r0.output() >> re.input();

    auto diagnostics = expand_subquery(graph);
    ASSERT_FALSE(diagnostics.empty()) << print_support(diagnostics);
    ASSERT_TRUE(contains(diagnostics, code_type::unsupported_scalar_subquery_placement));
}

} // namespace yugawara::analyzer::details
