#include <yugawara/analyzer/details/count_elements.h>

#include <gtest/gtest.h>

#include <takatori/relation/emit.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/project.h>
#include <takatori/relation/values.h>
#include <takatori/relation/intermediate/join.h>

#include <yugawara/binding/factory.h>
#include <yugawara/extension/relation/subquery.h>
#include <yugawara/extension/scalar/subquery.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

class count_elements_test : public ::testing::Test {
protected:
    binding::factory bindings;

    /// @brief returns a query graph with 1 operator and 4 elements (values, 1 column, and 2 rows)
    relation::graph_type query(descriptor::variable const& column) {
        relation::graph_type graph {};
        graph.insert(relation::values {
                { column },
                {
                        { constant(1) },
                        { constant(2) },
                },
        });
        return graph;
    }
};

TEST_F(count_elements_test, expression) {
    auto c0 = bindings.stream_variable("c0");
    EXPECT_EQ(count_elements(varref(c0)).elements, 1);

    auto count = count_elements(scalar::binary {
            scalar::binary_operator::add,
            varref(c0),
            scalar::binary { scalar::binary_operator::add, constant(1), constant(2) },
    });
    EXPECT_EQ(count.operators, 0);
    EXPECT_EQ(count.elements, 5);
}

TEST_F(count_elements_test, scalar_subquery) {
    auto c0 = bindings.stream_variable("c0");
    auto count = count_elements(scalar::binary {
            scalar::binary_operator::add,
            constant(1),
            extension::scalar::subquery { query(c0), c0 },
    });
    EXPECT_EQ(count.operators, 1);
    EXPECT_EQ(count.elements, 3 + 4);
}

TEST_F(count_elements_test, graph) {
    /*
     * values:r0 - filter:r1 - project:r2 - emit:r3
     */
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto graph = query(c0);
    auto&& r0 = *graph.begin();
    auto&& r1 = graph.insert(relation::filter {
            scalar::compare { scalar::comparison_operator::equal, varref(c0), constant(1) },
    });
    auto&& r2 = graph.insert(relation::project {
            relation::project::column { c1, varref(c0) },
    });
    auto&& r3 = graph.insert(relation::emit { c0, c1 });
    r0.output_ports()[0] >> r1.input();
    r1.output() >> r2.input();
    r2.output() >> r3.input();

    auto count = count_elements(graph);
    EXPECT_EQ(count.operators, 4);
    EXPECT_EQ(count.elements, 4 + (1 + 3) + (1 + 2) + (1 + 2));
}

TEST_F(count_elements_test, relation_subquery) {
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    relation::graph_type graph {};
    graph.insert(extension::relation::subquery { query(c0), { { c0, c1 } } });

    auto count = count_elements(graph);
    EXPECT_EQ(count.operators, 1 + 1);
    EXPECT_EQ(count.elements, 2 + 4);
}

TEST_F(count_elements_test, relation_subquery_shared) {
    /* inner query: g[0]
     *   values -*
     * inner query: g[i]
     *   subquery{g[i-1]} -*
     *   subquery{g[i-1]} -*
     */
    auto build = [&](std::size_t depth) {
        auto column = bindings.stream_variable();
        auto graph = query(column);
        for (std::size_t i = 0; i < depth; ++i) {
            auto shared = std::make_shared<relation::graph_type const>(std::move(graph));
            graph = {};
            auto left = bindings.stream_variable();
            auto right = bindings.stream_variable();
            graph.insert(extension::relation::subquery { shared, { { column, left } } });
            graph.insert(extension::relation::subquery { shared, { { column, right } } });
            column = left;
        }
        return graph;
    };
    {
        // operators: f(0) = 1, f(n) = 2 * (1 + f(n - 1))
        // elements: f(0) = 4, f(n) = 2 * (2 + f(n - 1))
        auto count = count_elements(build(3));
        EXPECT_EQ(count.operators, 22);
        EXPECT_EQ(count.elements, 60);
    }
    {
        // must visit each query graph just once, and must not overflow
        auto count = count_elements(build(1'000));
        EXPECT_GT(count.operators, 1'000'000'000);
        EXPECT_GT(count.elements, 1'000'000'000);
    }
}

} // namespace yugawara::analyzer::details
