#include <yugawara/analyzer/details/annotate_extremum_aggregates.h>

#include <cstddef>
#include <memory>

#include <gtest/gtest.h>

#include <takatori/util/stack_guard.h>

#include <takatori/type/primitive.h>

#include <takatori/relation/scan.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/project.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/limit.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/intermediate/aggregate.h>

#include <takatori/scalar/match.h>
#include <takatori/scalar/unary.h>

#include <yugawara/aggregate/configurable_provider.h>
#include <yugawara/binding/aggregate_function_info.h>
#include <yugawara/binding/factory.h>
#include <yugawara/storage/configurable_provider.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using sort_direction = ::takatori::relation::sort_direction;
using well_known_kind = binding::aggregate_function_info::well_known_kind;

class annotate_extremum_aggregates_test : public ::testing::Test {
protected:
    binding::factory bindings {};
    storage::configurable_provider storages {};
    aggregate::configurable_provider aggregates {};

    // CREATE TABLE T0 (K INT NOT NULL, N INT)
    std::shared_ptr<storage::table> t0 = storages.add_table({
            "T0",
            {
                    { "K", t::int4(), ~variable::nullable },
                    { "N", t::int4() },
            },
    });
    descriptor::variable t0k = bindings(t0->columns()[0]);
    descriptor::variable t0n = bindings(t0->columns()[1]);
    std::shared_ptr<storage::index> i0 = storages.add_index({ t0, "I0" });

    std::shared_ptr<aggregate::declaration const> min_function = aggregates.add({
            aggregate::declaration::minimum_builtin_function_id + 1,
            "min",
            t::int4(),
            {
                    t::int4(),
            },
            true,
    });
    std::shared_ptr<aggregate::declaration const> max_function = aggregates.add({
            aggregate::declaration::minimum_builtin_function_id + 2,
            "max",
            t::int4(),
            {
                    t::int4(),
            },
            true,
    });

    std::shared_ptr<aggregate::declaration const> count_function = aggregates.add({
            aggregate::declaration::minimum_builtin_function_id + 3,
            "count",
            t::int8(),
            {
                    t::int4(),
            },
            true,
    });

    descriptor::variable k = bindings.stream_variable("k");
    descriptor::variable n = bindings.stream_variable("n");
    descriptor::variable r = bindings.stream_variable("r");

    relation::scan& add_scan(relation::graph_type& graph) {
        return add_scan(graph, k, n);
    }

    relation::scan& add_scan(
            relation::graph_type& graph,
            descriptor::variable const& k_var,
            descriptor::variable const& n_var) {
        return graph.insert(relation::scan {
                bindings(*i0),
                {
                        { t0k, k_var },
                        { t0n, n_var },
                },
        });
    }

    // scan - filter[condition] - aggregate[MIN(argument)]
    relation::intermediate::aggregate& add_filtered_min(
            relation::graph_type& graph,
            scalar::expression&& condition,
            descriptor::variable const& argument) {
        auto&& in = add_scan(graph);
        auto&& cond = graph.insert(relation::filter { std::move(condition) });
        auto&& agg = add_aggregate(graph, min_marked(), argument);
        in.output() >> cond.input();
        cond.output() >> agg.input();
        return agg;
    }

    relation::intermediate::join& add_join(
            relation::graph_type& graph,
            relation::join_kind kind,
            relation::expression::output_port_type& left,
            relation::expression::output_port_type& right) {
        auto&& join = graph.insert(relation::intermediate::join {
                kind,
        });
        left >> join.left();
        right >> join.right();
        return join;
    }

    // the function descriptors which the SQL front-end marks as well-known
    descriptor::aggregate_function min_marked() {
        return bindings(std::make_shared<binding::aggregate_function_info>(min_function, well_known_kind::min));
    }

    descriptor::aggregate_function max_marked() {
        return bindings(std::make_shared<binding::aggregate_function_info>(max_function, well_known_kind::max));
    }

    relation::intermediate::aggregate& add_aggregate(
            relation::graph_type& graph,
            descriptor::aggregate_function function,
            descriptor::variable const& argument) {
        return graph.insert(relation::intermediate::aggregate {
                {},
                {
                        { std::move(function), argument, r },
                },
        });
    }

    static std::optional<sort_direction> early_stop_order_of(
            relation::intermediate::aggregate const& expr,
            std::size_t index = 0) {
        return binding::unwrap(expr.columns()[index].function()).early_stop_order();
    }
};

TEST_F(annotate_extremum_aggregates_test, max_nullable) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, max_marked(), n);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::descendant);
}

TEST_F(annotate_extremum_aggregates_test, min_not_null) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, min_marked(), k);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, min_marked(), n);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, through_filter) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& cond = graph.insert(relation::filter {
            compare(varref(n), constant(0)),
    });
    auto&& agg = add_aggregate(graph, min_marked(), k);
    in.output() >> cond.input();
    cond.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, group_keys) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = graph.insert(relation::intermediate::aggregate {
            {
                    n,
            },
            {
                    { max_marked(), k, r },
            },
    });
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, not_well_known) {
    // the function has the name "max", but the SQL front-end did not mark it as well-known
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, bindings(max_function), k);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, well_known_other_than_min_max) {
    // the result of COUNT is not decided by the first row of the ordered input
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(
            graph,
            bindings(std::make_shared<binding::aggregate_function_info>(count_function, well_known_kind::count)),
            k);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, shared_function_not_affected) {
    // the both aggregates share the same function information
    auto function = min_marked();
    relation::graph_type graph {};
    auto&& in0 = add_scan(graph);
    auto&& agg0 = graph.insert(relation::intermediate::aggregate {
            {},
            {
                    { function, k, r },
            },
    });
    auto&& in1 = add_scan(graph);
    auto r1 = bindings.stream_variable("r1");
    auto&& agg1 = graph.insert(relation::intermediate::aggregate {
            {},
            {
                    { function, n, r1 },
            },
    });
    in0.output() >> agg0.input();
    in1.output() >> agg1.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg0), sort_direction::ascendant);
    EXPECT_EQ(binding::unwrap(agg0.columns()[0].function()).well_known(), well_known_kind::min);
    EXPECT_FALSE(early_stop_order_of(agg1));
}

TEST_F(annotate_extremum_aggregates_test, through_limit) {
    // the order of the input does not matter
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& lim = graph.insert(relation::intermediate::limit {
            std::vector<descriptor::variable> {},
            std::vector<relation::intermediate::limit::sort_key> { { n } },
    });
    auto&& agg = add_aggregate(graph, min_marked(), k);
    in.output() >> lim.input();
    lim.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_defined_by_project) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto x = bindings.stream_variable("x");
    auto&& proj = graph.insert(relation::project {
            relation::project::column { varref(k), x },
    });
    auto&& agg = add_aggregate(graph, min_marked(), x);
    in.output() >> proj.input();
    proj.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, max_defined_by_project) {
    // MAX does not depend on the nullity of the argument
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto x = bindings.stream_variable("x");
    auto&& proj = graph.insert(relation::project {
            relation::project::column { varref(n), x },
    });
    auto&& agg = add_aggregate(graph, max_marked(), x);
    in.output() >> proj.input();
    proj.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::descendant);
}

TEST_F(annotate_extremum_aggregates_test, min_inner_join_right) {
    relation::graph_type graph {};
    auto k1 = bindings.stream_variable("k1");
    auto n1 = bindings.stream_variable("n1");
    auto&& left = add_scan(graph);
    auto&& right = add_scan(graph, k1, n1);
    auto&& join = add_join(graph, relation::join_kind::inner, left.output(), right.output());
    auto&& agg = add_aggregate(graph, min_marked(), k1);
    join.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_left_outer_join_right) {
    // the right columns may be padded with nulls
    relation::graph_type graph {};
    auto k1 = bindings.stream_variable("k1");
    auto n1 = bindings.stream_variable("n1");
    auto&& left = add_scan(graph);
    auto&& right = add_scan(graph, k1, n1);
    auto&& join = add_join(graph, relation::join_kind::left_outer, left.output(), right.output());
    auto&& agg = add_aggregate(graph, min_marked(), k1);
    join.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, min_left_outer_join_left) {
    relation::graph_type graph {};
    auto k1 = bindings.stream_variable("k1");
    auto n1 = bindings.stream_variable("n1");
    auto&& left = add_scan(graph);
    auto&& right = add_scan(graph, k1, n1);
    auto&& join = add_join(graph, relation::join_kind::left_outer, left.output(), right.output());
    auto&& agg = add_aggregate(graph, min_marked(), k);
    join.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_full_outer_join) {
    relation::graph_type graph {};
    auto k1 = bindings.stream_variable("k1");
    auto n1 = bindings.stream_variable("n1");
    auto&& left = add_scan(graph);
    auto&& right = add_scan(graph, k1, n1);
    auto&& join = add_join(graph, relation::join_kind::full_outer, left.output(), right.output());
    auto&& agg = add_aggregate(graph, min_marked(), k);
    join.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_compare) {
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            compare(varref(n), constant(0), scalar::comparison_operator::greater),
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_compare_in_conjunction) {
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            land(
                    compare(varref(k), constant(1)),
                    compare(constant(0), varref(n), scalar::comparison_operator::less)),
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_is_not_null) {
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            lnot(scalar::unary { scalar::unary_operator::is_null, varref(n) }),
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_match) {
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            scalar::match { scalar::match_operator::like, varref(n), constant(), constant() },
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_compare_in_disjunction) {
    // the rows with null may pass the other term
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            lor(
                    compare(varref(n), constant(0), scalar::comparison_operator::greater),
                    compare(varref(k), constant(1))),
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_compare_other) {
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            compare(varref(k), constant(0), scalar::comparison_operator::greater),
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_distinct_from) {
    // `n IS DISTINCT FROM 0` is true if n is null
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            compare(varref(n), constant(0), scalar::comparison_operator::is_distinct_from),
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, min_left_outer_join_right_filtered) {
    // the filter removes the rows padded with nulls
    relation::graph_type graph {};
    auto k1 = bindings.stream_variable("k1");
    auto n1 = bindings.stream_variable("n1");
    auto&& left = add_scan(graph);
    auto&& right = add_scan(graph, k1, n1);
    auto&& join = add_join(graph, relation::join_kind::left_outer, left.output(), right.output());
    auto&& cond = graph.insert(relation::filter {
            compare(varref(k1), constant(0), scalar::comparison_operator::greater),
    });
    auto&& agg = add_aggregate(graph, min_marked(), k1);
    join.output() >> cond.input();
    cond.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_EQ(early_stop_order_of(agg), sort_direction::ascendant);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable_is_null) {
    // `n IS NULL` keeps the rows with null
    relation::graph_type graph {};
    auto&& agg = add_filtered_min(
            graph,
            scalar::unary { scalar::unary_operator::is_null, varref(n) },
            n);

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, min_left_outer_join_right_filtered_inside) {
    // the filter in the right input never removes the rows padded with nulls
    relation::graph_type graph {};
    auto k1 = bindings.stream_variable("k1");
    auto n1 = bindings.stream_variable("n1");
    auto&& left = add_scan(graph);
    auto&& right = add_scan(graph, k1, n1);
    auto&& cond = graph.insert(relation::filter {
            compare(varref(n1), constant(0), scalar::comparison_operator::greater),
    });
    right.output() >> cond.input();
    auto&& join = add_join(graph, relation::join_kind::left_outer, left.output(), cond.output());
    auto&& agg = add_aggregate(graph, min_marked(), n1);
    join.output() >> agg.input();

    annotate_extremum_aggregates(graph);
    EXPECT_FALSE(early_stop_order_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, stack_guard) {
    if (!::takatori::util::run_with_stack_guard([] { return ::takatori::util::is_stack_guard_active(); })) {
        GTEST_SKIP() << "the stack guard is disabled (ENABLE_STACK_GUARD=OFF)";
    }
    /*
     * scan -\
     *        join -\
     * scan -/       join - ... - aggregate[MIN(k)]
     *        scan -/
     * NOTE: this uses joins because compilers may optimize the recursion on the operators with a single input
     */
    relation::graph_type graph {};
    auto* upstream = std::addressof(add_scan(graph).output());
    for (std::size_t i = 0; i < 50'000; ++i) {
        auto&& right = add_scan(graph, bindings.stream_variable(), bindings.stream_variable());
        upstream = std::addressof(add_join(graph, relation::join_kind::inner, *upstream, right.output()).output());
    }
    auto&& agg = add_aggregate(graph, min_marked(), k);
    *upstream >> agg.input();
    EXPECT_THROW(
            ::takatori::util::run_with_stack_guard([&] { annotate_extremum_aggregates(graph); }, 256UL * 1024UL, 64UL * 1024UL),
            ::takatori::util::stack_guard_error);
}

} // namespace yugawara::analyzer::details
