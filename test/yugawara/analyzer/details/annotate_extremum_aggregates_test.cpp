#include <yugawara/analyzer/details/annotate_extremum_aggregates.h>

#include <gtest/gtest.h>

#include <takatori/type/primitive.h>

#include <takatori/relation/scan.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/intermediate/aggregate.h>

#include <yugawara/aggregate/configurable_provider.h>
#include <yugawara/binding/aggregate_function_info.h>
#include <yugawara/binding/factory.h>
#include <yugawara/storage/configurable_provider.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using extremum_kind = binding::aggregate_function_info::extremum_kind;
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

    path_capability_options options {};

    descriptor::variable k = bindings.stream_variable("k");
    descriptor::variable n = bindings.stream_variable("n");
    descriptor::variable r = bindings.stream_variable("r");

    relation::scan& add_scan(relation::graph_type& graph) {
        return graph.insert(relation::scan {
                bindings(*i0),
                {
                        { t0k, k },
                        { t0n, n },
                },
        });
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

    static std::optional<extremum_kind> extremum_of(relation::intermediate::aggregate const& expr, std::size_t index = 0) {
        return binding::unwrap(expr.columns()[index].function()).extremum();
    }
};

TEST_F(annotate_extremum_aggregates_test, max_nullable) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, max_marked(), n);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph, options);
    EXPECT_EQ(extremum_of(agg), extremum_kind::maximum);
}

TEST_F(annotate_extremum_aggregates_test, min_not_null) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, min_marked(), k);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph, options);
    EXPECT_EQ(extremum_of(agg), extremum_kind::minimum);
}

TEST_F(annotate_extremum_aggregates_test, min_nullable) {
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, min_marked(), n);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph, options);
    EXPECT_FALSE(extremum_of(agg));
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

    annotate_extremum_aggregates(graph, options);
    EXPECT_EQ(extremum_of(agg), extremum_kind::minimum);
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

    annotate_extremum_aggregates(graph, options);
    EXPECT_FALSE(extremum_of(agg));
}

TEST_F(annotate_extremum_aggregates_test, not_well_known) {
    // the function has the name "max", but the SQL front-end did not mark it as well-known
    relation::graph_type graph {};
    auto&& in = add_scan(graph);
    auto&& agg = add_aggregate(graph, bindings(max_function), k);
    in.output() >> agg.input();

    annotate_extremum_aggregates(graph, options);
    EXPECT_FALSE(extremum_of(agg));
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

    annotate_extremum_aggregates(graph, options);
    EXPECT_EQ(extremum_of(agg0), extremum_kind::minimum);
    EXPECT_EQ(binding::unwrap(agg0.columns()[0].function()).well_known(), well_known_kind::min);
    EXPECT_FALSE(extremum_of(agg1));
}

} // namespace yugawara::analyzer::details
