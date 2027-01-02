#include <yugawara/compiler.h>

#include <algorithm>
#include <optional>

#include <gtest/gtest.h>

#include <takatori/type/primitive.h>
#include <takatori/type/character.h>
#include <takatori/type/table.h>

#include <takatori/value/character.h>

#include <takatori/scalar/function_call.h>
#include <takatori/scalar/binary.h>
#include <takatori/scalar/cast.h>
#include <takatori/scalar/let.h>

#include <takatori/relation/scan.h>
#include <takatori/relation/emit.h>
#include <takatori/relation/write.h>
#include <takatori/relation/apply.h>
#include <takatori/relation/filter.h>
#include <takatori/relation/project.h>
#include <takatori/relation/find.h>
#include <takatori/relation/values.h>
#include <takatori/relation/buffer.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/join_scan.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/aggregate.h>
#include <takatori/relation/step/join.h>

#include <takatori/plan/group.h>
#include <takatori/plan/process.h>
#include <takatori/plan/forward.h>

#include <takatori/statement/execute.h>
#include <takatori/statement/write.h>
#include <takatori/statement/create_table.h>
#include <takatori/statement/create_index.h>
#include <takatori/statement/rename_table.h>
#include <takatori/statement/rename_index.h>
#include <takatori/statement/rename_column.h>
#include <takatori/statement/drop_table.h>
#include <takatori/statement/drop_index.h>
#include <takatori/statement/create_foreign_catalog.h>
#include <takatori/statement/drop_foreign_catalog.h>
#include <takatori/statement/grant_table.h>
#include <takatori/statement/revoke_table.h>
#include <takatori/statement/empty.h>

#include <takatori/serializer/json_printer.h>

#include <yugawara/binding/factory.h>
#include <yugawara/binding/extract.h>
#include <yugawara/storage/configurable_provider.h>
#include <yugawara/variable/declaration.h>
#include <yugawara/function/declaration.h>

#include <yugawara/extension/scalar/subquery.h>
#include <yugawara/extension/scalar/exists.h>
#include <yugawara/extension/scalar/quantified_compare.h>
#include <yugawara/extension/relation/subquery.h>

#include <yugawara/testing/utils.h>
#include <yugawara/testing/mock_symbol_location_query.h>

namespace yugawara {

// import test utils
using namespace ::yugawara::testing;

namespace statement = ::takatori::statement;

using ::takatori::util::optional_ptr;
using ::takatori::util::string_builder;

class compiler_test: public ::testing::Test {
protected:
    binding::factory bindings {};

    runtime_feature_set runtime_features { compiler_options::default_runtime_features };
    std::shared_ptr<storage::configurable_provider> storages = std::make_shared<storage::configurable_provider>();
    std::shared_ptr<analyzer::index_estimator> indices {};

    std::shared_ptr<storage::table> t0 = storages->add_table({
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

    std::shared_ptr<storage::index> i0 = storages->add_index({ t0, "I0", });

    compiler_options options() {
        return {
                runtime_features,
                {},
                indices,
        };
    }

    descriptor::variable find_destination(
            descriptor::variable const& v,
            std::vector<relation::details::mapping_element> const& mappings,
            std::size_t skip = 0) {
        std::size_t round = skip + 1U;
        auto iter = mappings.begin();
        for (std::size_t step = 0; step < round; ++step) {
            if (iter == mappings.end()) {
                break;
            }
            if (step != 0) {
                ++iter;
            }
            iter = std::find_if(
                    iter, mappings.end(),
                    [&](relation::details::mapping_element const& e) {
                        return e.source() == v;
                    });
        }
        if (iter == mappings.end()) {
            throw std::domain_error(string_builder {}
                    << "missing mapping for: "
                    << v
                    << string_builder::to_string);
        }
        return iter->destination();
    }

    using location_id_set_type = remote::location_info::location_id_set_type;

    static bool contains_local(location_id_set_type const& locations) {
        return locations.find(remote::location_info::local_location_id) != locations.end();
    }

    static std::string diagnostics(compiler_result const& result) {
        std::ostringstream oss;
        for (auto&& d : result.diagnostics()) {
            oss << d << std::endl;
        }
        return oss.str();
    }

    static optional_ptr<compiler_result::diagnostic_type const> find_diagnostic(
            compiler_result::code_type code,
            compiler_result const& result) {
        for (auto&& d : result.diagnostics()) {
            if (d.code() == code) {
                return d;
            }
        }
        return {};
    }

    /*
     * checks the plan of: scan(remote) -> ... -> emit
     * =>
     * [scan(remote) -> ... -> offer] -> forward -> [take_flat -> ... -> emit]
     */
    static void check_remote_scan(compiler_result const& result, std::size_t remote_operators) {
        ASSERT_TRUE(result.operation_location_query());
        auto&& locations = *result.operation_location_query();

        auto&& stmt = downcast<statement::execute>(result.statement());
        std::size_t processes = 0;
        std::size_t exchanges = 0;
        for (auto&& step : stmt.execution_plan()) {
            if (step.kind() != plan::step_kind::process) {
                ++exchanges;
                EXPECT_EQ(step.kind(), plan::step_kind::forward);
                continue;
            }
            ++processes;
            auto&& operators = downcast<plan::process>(step).operators();
            bool remote = false;
            for (auto&& expression : operators) {
                // no fences remain
                EXPECT_NE(expression.kind(), relation::expression_kind::extension);
                remote = remote || expression.kind() == relation::expression_kind::scan;
            }
            if (remote) {
                EXPECT_EQ(operators.size(), remote_operators);
                EXPECT_EQ(locations.find(step), (location_id_set_type { 7 }));
            } else {
                // the other process can be executed in the local location
                auto step_locations = locations.find(step);
                EXPECT_NE(step_locations.find(remote::location_info::local_location_id), step_locations.end());
            }
        }
        EXPECT_EQ(processes, 2);
        EXPECT_EQ(exchanges, 1);
    }

    static void dump(compiler_result const& r) {
        std::cout << ::testing::UnitTest::GetInstance()->current_test_info()->name() << ": ";
        ::takatori::serializer::json_printer printer { std::cout };
        r.object_scanner()(
                r.statement(),
                ::takatori::serializer::json_printer { std::cout });
    }

    /// @brief SELECT T0.C0, T0.C1, T1.C0 FROM T0 JOIN T0 T1 ON T0.C0 = T1.C0
    relation::graph_type build_join() {
        relation::graph_type r;
        auto l0 = bindings.stream_variable("l0");
        auto l1 = bindings.stream_variable("l1");
        auto r0 = bindings.stream_variable("r0");
        auto&& in0 = r.insert(relation::scan {
                bindings(*i0),
                { { bindings(t0c0), l0 }, { bindings(t0c1), l1 } },
        });
        auto&& in1 = r.insert(relation::scan {
                bindings(*i0),
                { { bindings(t0c0), r0 } },
        });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                scalar::compare { scalar::comparison_operator::equal, varref(l0), varref(r0) },
        });
        auto&& out = r.insert(relation::emit { l0, l1, r0 });
        in0.output() >> join.left();
        in1.output() >> join.right();
        join.output() >> out.input();
        return r;
    }

    /**
     * @brief validates that the limit is inclusive.
     * @param accessor the accessor of the limit
     * @param size the actual size of the query
     */
    template<class Accessor>
    void validate_limit(Accessor&& accessor, std::size_t size) {
        ASSERT_GT(size, 0);
        {
            auto opts = options();
            accessor(opts.query_size_limits()) = size;
            auto result = compiler()(opts, build_join());
            EXPECT_TRUE(result) << diagnostics(result);
        }
        // NOTE: 0 does not mean unlimited
        for (std::size_t limit : { size - 1, std::size_t { 0 } }) {
            auto opts = options();
            accessor(opts.query_size_limits()) = limit;
            auto result = compiler()(opts, build_join());
            ASSERT_FALSE(result);
            ASSERT_EQ(result.diagnostics().size(), 1);
            EXPECT_EQ(result.diagnostics()[0].code(), compiler_code::exceed_query_size_limit);
        }
    }
};

TEST_F(compiler_test, operation_location_query_absent) {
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

    auto opts = options();
    ASSERT_FALSE(opts.symbol_location_query());

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result);
    EXPECT_FALSE(result.operation_location_query());
}

TEST_F(compiler_test, operation_location_query_local) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 0 });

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

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);
    ASSERT_TRUE(result.operation_location_query());
    auto&& locations = *result.operation_location_query();

    auto&& stmt = downcast<statement::execute>(result.statement());
    for (auto&& step : stmt.execution_plan()) {
        EXPECT_TRUE(contains_local(locations.find(step)));
    }
    EXPECT_TRUE(contains_local(locations.find(stmt)));
}

TEST_F(compiler_test, operation_location_query_remote_process) {
    auto t1 = storages->add_table({
            "T1",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4() },
            },
    });
    auto i1 = storages->add_index({ t1, "I1", });

    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 0 });
    query->tables.emplace(t1.get(), location_id_set_type { 7 });

    /*
     * SELECT T0.C0 FROM T0 JOIN T1 ON T0.C1 = T1.C1
     * - by shuffle join: T1 is scanned in an individual process (scan -> offer)
     */
    relation::graph_type r;
    auto t0_c0 = bindings.stream_variable("t0_c0");
    auto t0_c1 = bindings.stream_variable("t0_c1");
    auto t1_c1 = bindings.stream_variable("t1_c1");
    auto&& in0 = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), t0_c0 },
                    { bindings(t0c1), t0_c1 },
            },
    });
    auto&& in1 = r.insert(relation::scan {
            bindings(*i1),
            {
                    { bindings(t1->columns()[1]), t1_c1 },
            },
    });
    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(varref(t0_c1), varref(t1_c1)),
    });
    auto&& out = r.insert(relation::emit { t0_c0 });
    in0.output() >> join.left();
    in1.output() >> join.right();
    join.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::index_join);
    opts.runtime_features().erase(runtime_feature::broadcast_exchange);
    opts.runtime_features().erase(runtime_feature::broadcast_join_scan);
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);
    ASSERT_TRUE(result.operation_location_query());
    auto&& locations = *result.operation_location_query();

    auto&& stmt = downcast<statement::execute>(result.statement());
    std::size_t remote_processes = 0;
    for (auto&& step : stmt.execution_plan()) {
        if (step.kind() != plan::step_kind::process) {
            continue;
        }
        bool remote = false;
        for (auto&& expression : downcast<plan::process>(step).operators()) {
            if (expression.kind() == relation::expression_kind::scan) {
                auto&& index = binding::extract<storage::index>(downcast<relation::scan>(expression).source());
                remote = remote || std::addressof(index) == i1.get();
            }
        }
        if (remote) {
            ++remote_processes;
            EXPECT_EQ(locations.find(step), (location_id_set_type { 7 }));
        } else {
            EXPECT_TRUE(contains_local(locations.find(step)));
        }
    }
    EXPECT_EQ(remote_processes, 1);
}

TEST_F(compiler_test, operation_location_query_empty_process) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });
    query->locations.emplace(7, remote::location_info { 7, "remote" });

    // [scan(remote) -> emit(local)]: built as a step plan, so that no fences are inserted
    plan::graph_type p;
    auto&& p0 = p.insert(plan::process {});
    auto c0 = bindings.stream_variable("c0");
    auto&& in = p0.operators().insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& out = p0.operators().insert(relation::emit { c0 });
    in.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.location_options().remote_relation_expression_kinds().erase(relation::expression_kind::emit);

    auto result = compiler()(opts, statement::execute { std::move(p) });
    ASSERT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::empty_operation_location, result)) << diagnostics(result);
    EXPECT_FALSE(result.operation_location_query());
}

TEST_F(compiler_test, operation_location_query_allow_empty) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    // [scan(remote) -> emit(local)]: built as a step plan, so that no fences are inserted
    plan::graph_type p;
    auto&& p0 = p.insert(plan::process {});
    auto c0 = bindings.stream_variable("c0");
    auto&& in = p0.operators().insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& out = p0.operators().insert(relation::emit { c0 });
    in.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.location_options().allow_empty_operation_location() = true;
    opts.location_options().remote_relation_expression_kinds().erase(relation::expression_kind::emit);

    auto result = compiler()(opts, statement::execute { std::move(p) });
    ASSERT_TRUE(result) << diagnostics(result);
    ASSERT_TRUE(result.operation_location_query());
    auto&& locations = *result.operation_location_query();

    auto&& stmt = downcast<statement::execute>(result.statement());
    ASSERT_EQ(stmt.execution_plan().size(), 1);
    for (auto&& step : stmt.execution_plan()) {
        EXPECT_EQ(locations.find(step), (location_id_set_type {}));
    }
}

TEST_F(compiler_test, operation_location_query_empty_table) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type {});

    // scan(nowhere) -> emit(local): fences cannot separate the scan which cannot be executed in any locations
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

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::empty_operation_location, result)) << diagnostics(result);
    EXPECT_FALSE(result.operation_location_query());
}

TEST_F(compiler_test, operation_location_query_empty_table_allowed) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type {});

    // scan(nowhere) -> emit(local)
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

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.location_options().allow_empty_operation_location() = true;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);
    ASSERT_TRUE(result.operation_location_query());
    auto&& locations = *result.operation_location_query();

    auto&& stmt = downcast<statement::execute>(result.statement());
    ASSERT_EQ(stmt.execution_plan().size(), 1);
    for (auto&& step : stmt.execution_plan()) {
        EXPECT_EQ(locations.find(step), (location_id_set_type {}));
    }
}

TEST_F(compiler_test, operation_location_query_fence) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    /*
     * scan(remote) -> filter -> emit
     * =>
     * [scan(remote) -> filter -> offer] -> forward -> [take_flat -> emit]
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
    auto&& filter = r.insert(relation::filter {
            compare(varref(c1), constant(1)),
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    // the filter goes over the fence, because it can be executed in the remote location
    check_remote_scan(result, 3);
}

TEST_F(compiler_test, operation_location_query_fence_filter_kind_not_remote) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    /*
     * scan(remote) -> filter -> emit
     * =>
     * [scan(remote) -> offer] -> forward -> [take_flat -> filter -> emit]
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
    auto&& filter = r.insert(relation::filter {
            compare(varref(c1), constant(1)),
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.location_options().remote_relation_expression_kinds().erase(relation::expression_kind::filter);

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    // the filter does not go over the fence, because filter operators can be executed only in the local location
    check_remote_scan(result, 2);
}

TEST_F(compiler_test, operation_location_query_fence_local_function) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    auto func = std::make_shared<function::declaration>(function::declaration {
            function::declaration::minimum_builtin_function_id + 1,
            "f",
            t::boolean {},
            {
                    t::int4 {},
            },
    });
    query->functions.emplace(func.get(), location_id_set_type { 0 });

    /*
     * scan(remote) -> filter -> emit
     * =>
     * [scan(remote) -> offer] -> forward -> [take_flat -> filter -> emit]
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
    auto&& filter = r.insert(relation::filter {
            scalar::function_call {
                    bindings(func),
                    {
                            varref(c1),
                    },
            },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    // the filter does not go over the fence, because the function can be executed only in the local location
    check_remote_scan(result, 2);
}

TEST_F(compiler_test, operation_location_query_pull_up_fence) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    /*
     * scan(remote) -> project -> filter -> emit
     * =>
     * [scan(remote) -> project -> filter -> offer] -> forward -> [take_flat -> emit]
     */
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto x0 = bindings.stream_variable("x0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    scalar::binary {
                            scalar::binary_operator::add,
                            varref(c0),
                            constant(1),
                    },
                    x0,
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(x0), constant(1)),
    });
    auto&& out = r.insert(relation::emit { x0 });
    in.output() >> project.input();
    project.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    // the project and the filter go into the remote process, because both can be executed in the remote location
    check_remote_scan(result, 4);
}

TEST_F(compiler_test, operation_location_query_pull_up_fence_local_project) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    auto func = std::make_shared<function::declaration>(function::declaration {
            function::declaration::minimum_builtin_function_id + 1,
            "f",
            t::int4 {},
            {
                    t::int4 {},
            },
    });
    query->functions.emplace(func.get(), location_id_set_type { 0 });

    /*
     * scan(remote) -> project -> filter -> emit
     * =>
     * [scan(remote) -> offer] -> forward -> [take_flat -> project -> filter -> emit]
     */
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto x0 = bindings.stream_variable("x0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    scalar::function_call {
                            bindings(func),
                            {
                                    varref(c0),
                            },
                    },
                    x0,
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref(x0), constant(1)),
    });
    auto&& out = r.insert(relation::emit { x0 });
    in.output() >> project.input();
    project.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    // the fence stays, because the project can be executed only in the local location
    check_remote_scan(result, 2);
}

TEST_F(compiler_test, operation_location_query_pull_up_fence_terms_order) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    auto func = std::make_shared<function::declaration>(function::declaration {
            function::declaration::minimum_builtin_function_id + 1,
            "f",
            t::boolean {},
            {
                    t::int4 {},
            },
    });
    query->functions.emplace(func.get(), location_id_set_type { 0 });

    /*
     * scan(remote) -> project -> filter(f(x0) AND x0 = 1) -> emit
     * =>
     * [scan(remote) -> project -> filter(x0 = 1) -> offer] -> forward -> [take_flat -> filter(f(x0)) -> emit]
     */
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto x0 = bindings.stream_variable("x0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    scalar::binary {
                            scalar::binary_operator::add,
                            varref(c0),
                            constant(1),
                    },
                    x0,
            },
    });
    auto&& filter = r.insert(relation::filter {
            land(
                    scalar::function_call {
                            bindings(func),
                            {
                                    varref(x0),
                            },
                    },
                    compare(varref(x0), constant(1))),
    });
    auto&& out = r.insert(relation::emit { x0 });
    in.output() >> project.input();
    project.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    // the term without the local function is placed next to the project, and goes into the remote process
    check_remote_scan(result, 4);
}

TEST_F(compiler_test, operation_location_query_allow_empty_restricted) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    // scan(remote) -> emit(local)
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

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.location_options().allow_empty_operation_location() = true;
    opts.restricted_features() += {
            restricted_feature::relation_remote_symbol,
    };

    auto result = compiler()(opts, std::move(r));
    ASSERT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::unsupported_feature, result)) << diagnostics(result);
}

TEST_F(compiler_test, operation_location_query_empty_statement) {
    auto t1 = storages->add_table({
            "T1",
            {
                    { "C0", t::int4() },
            },
    });

    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7, 8 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });
    query->tables.emplace(t1.get(), location_id_set_type { 8 });

    auto opts = options();
    opts.symbol_location_query() = query;

    auto result = compiler()(opts, statement::grant_table {
            {
                    { bindings(t0), {}, {} },
                    { bindings(t1), {}, {} },
            },
    });
    ASSERT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::empty_operation_location, result)) << diagnostics(result);
    EXPECT_FALSE(result.operation_location_query());
}

TEST_F(compiler_test, operation_location_query_restricted) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 7 });

    // scan(remote) -> emit(local)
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

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.restricted_features() += {
            restricted_feature::relation_remote_symbol,
    };

    auto result = compiler()(opts, std::move(r));
    ASSERT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::unsupported_feature, result)) << diagnostics(result);
    EXPECT_FALSE(find_diagnostic(compiler_code::empty_operation_location, result)) << diagnostics(result);
    EXPECT_FALSE(result.operation_location_query());
}

TEST_F(compiler_test, operation_location_query_restricted_empty_table) {
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type {});

    // scan(nowhere) -> emit(local): either unsupported_feature or empty_operation_location is reported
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

    auto opts = options();
    opts.symbol_location_query() = query;
    opts.restricted_features() += {
            restricted_feature::relation_remote_symbol,
    };

    auto result = compiler()(opts, std::move(r));
    ASSERT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::unsupported_feature, result)
            || find_diagnostic(compiler_code::empty_operation_location, result)) << diagnostics(result);
    EXPECT_FALSE(result.operation_location_query());
}

TEST_F(compiler_test, query_size_limits_default) {
    // must be enabled by default
    query_size_limits const limits = compiler_options {}.query_size_limits();
    EXPECT_EQ(limits.max_element_count(), query_size_limits::default_max_element_count);
    EXPECT_EQ(limits.max_intermediate_operator_count(), query_size_limits::default_max_intermediate_operator_count);
    EXPECT_EQ(limits.max_step_count(), query_size_limits::default_max_step_count);
    EXPECT_EQ(limits.max_process_operator_count(), query_size_limits::default_max_process_operator_count);
    EXPECT_EQ(limits.max_total_exchange_column_count(), query_size_limits::default_max_total_exchange_column_count);
    EXPECT_EQ(limits.max_expression_growth(), query_size_limits::default_max_expression_growth);
}

TEST_F(compiler_test, max_element_count) {
    // 4 operators, 6 columns, and 3 expressions
    validate_limit(
            [](auto& limits) -> auto& {
                return limits.max_element_count();
            },
            13);
}

TEST_F(compiler_test, max_intermediate_operator_count) {
    validate_limit(
            [](auto& limits) -> auto& {
                return limits.max_intermediate_operator_count();
            },
            4);
}

TEST_F(compiler_test, max_step_count) {
    auto opts = options();
    auto result = compiler()(opts, build_join());
    ASSERT_TRUE(result) << diagnostics(result);
    auto&& plan = downcast<statement::execute>(result.statement()).execution_plan();
    validate_limit(
            [](auto& limits) -> auto& {
                return limits.max_step_count();
            },
            plan.size());
}

TEST_F(compiler_test, max_process_operator_count) {
    auto opts = options();
    auto result = compiler()(opts, build_join());
    ASSERT_TRUE(result) << diagnostics(result);
    std::size_t size = 0;
    for (auto&& step : downcast<statement::execute>(result.statement()).execution_plan()) {
        if (step.kind() == plan::process::tag) {
            size = std::max(size, downcast<plan::process>(step).operators().size());
        }
    }
    validate_limit(
            [](auto& limits) -> auto& {
                return limits.max_process_operator_count();
            },
            size);
}

TEST_F(compiler_test, max_total_exchange_column_count) {
    // l0, l1, and r0
    runtime_features.erase(runtime_feature::broadcast_exchange);
    validate_limit(
            [](auto& limits) -> auto& {
                return limits.max_total_exchange_column_count();
            },
            3);
}

TEST_F(compiler_test, max_expression_growth) {
    runtime_features.insert(runtime_feature::always_inline_scalar_local_variables);
    auto opts = options();
    auto build = [&](std::size_t depth) {
        relation::graph_type r;
        auto c0 = bindings.stream_variable("c0");
        auto x0 = bindings.stream_variable("x0");
        auto&& in = r.insert(relation::scan { bindings(*i0), { { bindings(t0c0), c0 } } });
        std::unique_ptr<scalar::expression> value = ::takatori::util::clone_unique(varref(c0));
        for (std::size_t i = 0; i < depth; ++i) {
            auto v = bindings.stream_variable();
            value = ::takatori::util::clone_unique(scalar::let {
                    scalar::let::declarator { v, std::move(value) },
                    scalar::binary { scalar::binary_operator::add, varref(v), varref(v) },
            });
        }
        std::vector<relation::project::column> columns {};
        columns.emplace_back(x0, std::move(value));
        auto&& project = r.insert(relation::project { std::move(columns) });
        auto&& out = r.insert(relation::emit { x0 });
        in.output() >> project.input();
        project.output() >> out.input();
        return r;
    };
    {
        // 0 + 2 + 6
        opts.query_size_limits().max_expression_growth() = 8;
        auto result = compiler()(opts, build(3));
        ASSERT_TRUE(result) << diagnostics(result);
    }
    {
        opts.query_size_limits().max_expression_growth() = 7;
        auto result = compiler()(opts, build(3));
        ASSERT_FALSE(result);
        EXPECT_TRUE(find_diagnostic(compiler_code::exceed_query_size_limit, result)) << diagnostics(result);
    }
    {
        // must stop before creating the copies
        opts.query_size_limits().max_expression_growth() = 1'000;
        auto result = compiler()(opts, build(100));
        ASSERT_FALSE(result);
        EXPECT_TRUE(find_diagnostic(compiler_code::exceed_query_size_limit, result)) << diagnostics(result);
    }
}

TEST_F(compiler_test, graph_emit) {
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
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> out.input();

    auto result = compiler()(options(), std::move(r));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    ASSERT_EQ(c.execution_plan().size(), 1);
    auto&& p0 = find(c.execution_plan(), in);

    ASSERT_EQ(p0.operators().size(), 2);
    ASSERT_TRUE(p0.operators().contains(in));
    ASSERT_TRUE(p0.operators().contains(out));

    ASSERT_EQ(in.columns().size(), 1);
    EXPECT_EQ(in.columns()[0].source(), bindings(t0c0));
    auto&& c0p0 = in.columns()[0].destination();

    ASSERT_EQ(out.columns().size(), 1);
    EXPECT_EQ(out.columns()[0].source(), c0p0);

    EXPECT_EQ(result.type_of(bindings(t0c0)), t::int4());
    EXPECT_EQ(result.type_of(c0p0), t::int4());

    dump(result);

    // inspection
    {
        auto inspection = compiler().inspect(c);
        ASSERT_TRUE(inspection);

        EXPECT_EQ(inspection->type_of(bindings(t0c0)), t::int4());
        EXPECT_EQ(inspection->type_of(c0p0), t::int4());
    }
    {
        auto inspection = compiler().inspect(c.execution_plan());
        ASSERT_TRUE(inspection);

        EXPECT_EQ(inspection->type_of(bindings(t0c0)), t::int4());
        EXPECT_EQ(inspection->type_of(c0p0), t::int4());
    }
}

TEST_F(compiler_test, graph_insert_self_reference) {
    /*
     * scan(T0) - write{insert}(T0)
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
    auto&& out = r.insert(relation::write {
            relation::write_kind::insert,
            bindings(*i0),
            {
                    { c1, bindings(t0c0) },
            },
            {
                    { c1, bindings(t0c0) },
                    { c0, bindings(t0c1) },
            },
    });
    in.output() >> out.input();

    auto result = compiler()(options(), std::move(r));
    ASSERT_TRUE(result);

    /*
     * scan(T0) - offer - [forward{blocking}] - take_flat - write{insert}(T0)
     */
    auto&& c = downcast<statement::execute>(result.statement());
    ASSERT_EQ(c.execution_plan().size(), 3);
    auto&& p0 = find(c.execution_plan(), in);
    auto&& p1 = find(c.execution_plan(), out);
    ASSERT_NE(p0, p1);
    ASSERT_EQ(p0.downstreams().size(), 1);
    ASSERT_EQ(p1.upstreams().size(), 1);
    ASSERT_EQ(p0.downstreams()[0], p1.upstreams()[0]);
    auto&& e0 = downcast<plan::forward>(p1.upstreams()[0]);
    EXPECT_TRUE(e0.blocking());
    EXPECT_EQ(e0.columns().size(), 2);

    dump(result);
}

TEST_F(compiler_test, graph_insert_self_reference_disabled) {
    /*
     * scan(T0) - write{insert}(T0)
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
    auto&& out = r.insert(relation::write {
            relation::write_kind::insert,
            bindings(*i0),
            {
                    { c1, bindings(t0c0) },
            },
            {
                    { c1, bindings(t0c0) },
                    { c0, bindings(t0c1) },
            },
    });
    in.output() >> out.input();

    auto opts = options();
    EXPECT_TRUE(opts.enable_write_read_isolation());
    opts.enable_write_read_isolation() = false;
    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result);

    // the plan is not changed
    auto&& c = downcast<statement::execute>(result.statement());
    ASSERT_EQ(c.execution_plan().size(), 1);

    dump(result);
}

TEST_F(compiler_test, graph_update) {
    // NOTE: without the primary key, the write is isolated by an extra exchange (see collect_exchange_steps())
    auto primary = storages->add_index({
            t0,
            "T0",
            {
                    t0c0,
            },
            {},
            {
                    storage::index_feature::primary,
                    storage::index_feature::find,
                    storage::index_feature::scan,
                    storage::index_feature::unique,
            },
    });
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& in = r.insert(relation::scan {
            bindings(*primary),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto&& filter = r.insert(relation::filter {
            compare(varref { c1 }, constant(0)),
    });
    auto x2 = bindings.stream_variable("x2");
    auto&& project = r.insert(relation::project {
            relation::project::column {
                    scalar::binary {
                            scalar::binary_operator::add,
                            varref { c2 },
                            constant(1)
                    },
                    x2,
            },
    });
    auto&& out = r.insert(relation::write {
            relation::write_kind::update,
            bindings(*primary),
            {
                    { c0, bindings(t0c0) },
            },
            {
                    { x2, bindings(t0c2) },
            },
    });
    in.output() >> filter.input();
    filter.output() >> project.input();
    project.output() >> out.input();

    storages->add_index({
            t0,
            "I0C1",
            {
                    t0c1,
            },
            {},
            {
                    storage::index_feature::find,
            },
    });
    auto result = compiler()(options(), std::move(r));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    ASSERT_EQ(c.execution_plan().size(), 1);
    auto&& p0 = find(c.execution_plan(), out);

    ASSERT_EQ(p0.operators().size(), 3);
    auto&& find = head<relation::find>(p0.operators());
    auto&& prj = next<relation::project>(find.output());
    auto&& wrt = next<relation::write>(prj.output());

    ASSERT_EQ(find.columns().size(), 2);
    EXPECT_EQ(find.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(find.columns()[1].source(), bindings(t0c2));
    auto&& c0p0 = find.columns()[0].destination();
    auto&& c2p0 = find.columns()[1].destination();
    ASSERT_EQ(find.keys().size(), 1);
    EXPECT_EQ(find.keys()[0].variable(), bindings(t0c1));
    EXPECT_EQ(find.keys()[0].value(), constant(0));

    ASSERT_EQ(prj.columns().size(), 1);
    EXPECT_EQ(prj.columns()[0].value(), (scalar::binary {
            scalar::binary_operator::add,
            varref { c2p0 },
            constant(1)
    }));
    auto&& x2p0 = prj.columns()[0].variable();

    ASSERT_EQ(wrt.keys().size(), 1);
    EXPECT_EQ(wrt.keys()[0].source(), c0p0);
    EXPECT_EQ(wrt.keys()[0].destination(), bindings(t0c0));

    ASSERT_EQ(wrt.columns().size(), 1);
    EXPECT_EQ(wrt.columns()[0].source(), x2p0);

    EXPECT_EQ(result.type_of(c0p0), t::int4());
    EXPECT_EQ(result.type_of(c2p0), t::int4());
    EXPECT_EQ(result.type_of(x2p0), t::int4());

    EXPECT_EQ(result.type_of(prj.columns()[0].value()), t::int4());
    {
        auto&& b = downcast<scalar::binary>(prj.columns()[0].value());
        EXPECT_EQ(result.type_of(b.left()), t::int4());
        EXPECT_EQ(result.type_of(b.right()), t::int4());
    }

    dump(result);
}

TEST_F(compiler_test, graph_error) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto&& in = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    // WHERE C0 + 1
    auto&& filter = r.insert(relation::filter {
            scalar::binary {
                    scalar::binary_operator::add,
                    varref { c0 },
                    constant(1),
            },
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> filter.input();
    filter.output() >> out.input();

    auto result = compiler()(options(), std::move(r));
    EXPECT_FALSE(result);

    ASSERT_EQ(result.diagnostics().size(), 1);
    EXPECT_TRUE(find_diagnostic(compiler_code::inconsistent_type, result));
}

TEST_F(compiler_test, write) {
    auto result = compiler()(options(), statement::write {
            statement::write_kind::insert,
            bindings(*i0),
            {
                    bindings(t0c0),
                    bindings(t0c1),
                    bindings(t0c2),
            },
            {
                    {
                            constant(0),
                            constant(1),
                            constant(2),
                    },
            },
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::write>(result.statement());

    EXPECT_EQ(c.operator_kind(), statement::write_kind::insert);
    EXPECT_EQ(c.destination(), bindings(*i0));
    ASSERT_EQ(c.columns().size(), 3);
    EXPECT_EQ(c.columns()[0], bindings(t0c0));
    EXPECT_EQ(c.columns()[1], bindings(t0c1));
    EXPECT_EQ(c.columns()[2], bindings(t0c2));
    ASSERT_EQ(c.tuples().size(), 1);
    EXPECT_EQ(result.type_of(bindings(t0c0)), t::int4());
    EXPECT_EQ(result.type_of(bindings(t0c1)), t::int4());
    EXPECT_EQ(result.type_of(bindings(t0c2)), t::int4());
    {
        auto&& vs = c.tuples()[0].elements();
        ASSERT_EQ(vs.size(), 3);
        EXPECT_EQ(vs[0], constant(0));
        EXPECT_EQ(vs[1], constant(1));
        EXPECT_EQ(vs[2], constant(2));

        EXPECT_EQ(result.type_of(vs[0]), t::int4());
        EXPECT_EQ(result.type_of(vs[1]), t::int4());
        EXPECT_EQ(result.type_of(vs[2]), t::int4());
    }
}

TEST_F(compiler_test, write_error) {
    auto result = compiler()(options(), statement::write {
            statement::write_kind::insert,
            bindings(*i0),
            {
                    bindings(t0c0),
                    bindings(t0c1),
                    bindings(t0c2),
            },
            {
                    {
                            constant(0),
                            boolean(false),
                            constant(2),
                    },
            },
    });
    EXPECT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::inconsistent_type, result));
}

TEST_F(compiler_test, create_table) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto tbl = std::make_shared<storage::table>(::takatori::util::clone_tag, storage::table {
            "T",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4() },
                    { "C2", t::int4() },
            },
    });
    auto idx = std::make_shared<storage::index>(storage::index {
            tbl,
            "I",
            {
                    { tbl->columns()[0] }
            }
    });
    auto result = compiler()(options(), statement::create_table {
            bindings(sch),
            bindings(tbl),
            bindings(idx),
            {},
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::create_table>(result.statement());

    auto&& rt = binding::extract(c.definition());
    EXPECT_NE(std::addressof(rt), tbl.get());
    EXPECT_EQ(rt.simple_name(), tbl->simple_name());

    auto&& rk = binding::extract<storage::index>(c.primary_key());
    EXPECT_NE(std::addressof(rk), idx.get());
    EXPECT_EQ(rk.simple_name(), idx->simple_name());
    EXPECT_EQ(std::addressof(rk.table()), std::addressof(rt));
}

TEST_F(compiler_test, create_table_default_value_immediate_inconsistent) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto tbl = std::make_shared<storage::table>(::takatori::util::clone_tag, storage::table {
            "T",
            {
                    { "C0", t::int4() },
                    { "C1", t::int4(), variable::nullable, v::character { "X" } },
                    { "C2", t::int4() },
            },
    });
    auto idx = std::make_shared<storage::index>(storage::index {
            tbl,
            "I",
            {
                    { tbl->columns()[0] }
            }
    });
    auto result = compiler()(options(), statement::create_table {
            bindings(sch),
            bindings(tbl),
            bindings(idx),
            {},
    });
    EXPECT_FALSE(result);
    EXPECT_TRUE(find_diagnostic(compiler_code::inconsistent_type, result));
}

TEST_F(compiler_test, create_index) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto result = compiler()(options(), statement::create_index {
            bindings(sch),
            bindings(i0),
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::create_index>(result.statement());
    auto&& r = binding::extract<storage::index>(c.definition());
    EXPECT_NE(std::addressof(r), i0.get());
    EXPECT_EQ(r.simple_name(), i0->simple_name());
    EXPECT_EQ(r.shared_table(), t0);
}

TEST_F(compiler_test, rename_table) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto result = compiler()(options(), statement::rename_table {
            bindings(sch),
            bindings(t0),
            "T1",
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::rename_table>(result.statement());
    auto&& schema = binding::extract(c.schema());
    auto&& table = binding::extract(c.target());
    EXPECT_EQ(*sch, schema);
    EXPECT_EQ(*t0, table);
    EXPECT_EQ("T1", c.replacement());
}

TEST_F(compiler_test, rename_index) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto result = compiler()(options(), statement::rename_index {
            bindings(sch),
            bindings(i0),
            "I1",
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::rename_index>(result.statement());
    auto&& schema = binding::extract(c.schema());
    auto&& index = binding::extract<storage::index>(c.target());
    EXPECT_EQ(*sch, schema);
    EXPECT_EQ(*i0, index);
    EXPECT_EQ("I1", c.replacement());
}

TEST_F(compiler_test, rename_column) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto result = compiler()(options(), statement::rename_column {
            bindings(t0),
            bindings(t0->columns()[0]),
            "x",
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::rename_column>(result.statement());
    auto&& table = binding::extract(c.table());
    auto&& column = binding::extract<storage::column>(c.target());
    EXPECT_EQ(*t0, table);
    EXPECT_EQ(t0->columns()[0], column);
    EXPECT_EQ("x", c.replacement());
}

TEST_F(compiler_test, drop_table) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto result = compiler()(options(), statement::drop_table {
            bindings(sch),
            bindings(t0),
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::drop_table>(result.statement());
    auto&& schema = binding::extract(c.schema());
    auto&& table = binding::extract(c.target());
    EXPECT_EQ(*sch, schema);
    EXPECT_EQ(*t0, table);
}

TEST_F(compiler_test, drop_index) {
    auto sch = std::make_shared<schema::declaration>("SC");
    auto result = compiler()(options(), statement::drop_index {
            bindings(sch),
            bindings(i0),
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::drop_index>(result.statement());
    auto&& schema = binding::extract(c.schema());
    auto&& index = binding::extract<storage::index>(c.target());
    EXPECT_EQ(*sch, schema);
    EXPECT_EQ(*i0, index);
}

TEST_F(compiler_test, create_foreign_catalog) {
    auto result = compiler()(options(), statement::create_foreign_catalog {
            "remote_catalog",
            "remote_server",
            {
                    statement::create_foreign_catalog_option_kind::if_catalog_not_exists,
                    statement::create_foreign_catalog_option_kind::if_server_exists,
            },
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::create_foreign_catalog>(result.statement());
    EXPECT_EQ(c.catalog_name(), "remote_catalog");
    EXPECT_EQ(c.server_name(), "remote_server");
    EXPECT_EQ(c.options(), (statement::create_foreign_catalog::option_set_type {
            statement::create_foreign_catalog_option_kind::if_catalog_not_exists,
            statement::create_foreign_catalog_option_kind::if_server_exists,
    }));
}

TEST_F(compiler_test, drop_foreign_catalog) {
    auto result = compiler()(options(), statement::drop_foreign_catalog {
            "remote_catalog",
            {
                    statement::drop_foreign_catalog_option_kind::if_catalog_exists,
            },
    });
    ASSERT_TRUE(result);
    dump(result);

    auto&& c = downcast<statement::drop_foreign_catalog>(result.statement());
    EXPECT_EQ(c.catalog_name(), "remote_catalog");
    EXPECT_EQ(c.options(), (statement::drop_foreign_catalog::option_set_type {
            statement::drop_foreign_catalog_option_kind::if_catalog_exists,
    }));
}

TEST_F(compiler_test, grant_table) {
    auto result = compiler()(options(), statement::grant_table {
            {
                    bindings(t0),
                    {
                            statement::table_action_kind::select,
                    },
                    {
                            {
                                    statement::authorization_user_kind::specified,
                                    "admin",
                                    {
                                        statement::table_action_kind::control,
                                    },
                            },
                    },
            },
    });
    ASSERT_TRUE(result);
    dump(result);
}

TEST_F(compiler_test, revoke_table) {
    auto result = compiler()(options(), statement::revoke_table {
            {
                    bindings(t0),
                    {
                            statement::table_action_kind::select,
                    },
                    {
                            {
                                    statement::authorization_user_kind::specified,
                                    "admin",
                                    {
                                        statement::table_action_kind::control,
                                    },
                            },
                    },
            },
    });
    ASSERT_TRUE(result);
    dump(result);
}

TEST_F(compiler_test, empty) {
    auto result = compiler()(options(), statement::empty {});
    ASSERT_TRUE(result);
    dump(result);
}

TEST_F(compiler_test, inspect_scalar) {
    scalar::immediate expr {
            v::int4 { 100 },
            t::int4 {},
    };

    auto result = compiler().inspect(expr);
    ASSERT_TRUE(result);

    EXPECT_EQ(result->type_of(expr), t::int4 {});
}

TEST_F(compiler_test, inspect_relation) {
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
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> out.input();

    auto inspection = compiler().inspect(r);
    ASSERT_TRUE(inspection);

    EXPECT_EQ(inspection->type_of(bindings(t0c0)), t::int4());
    EXPECT_EQ(inspection->type_of(c0), t::int4());
}

TEST_F(compiler_test, fix_heap_reuse) {
    auto t_c = storages->add_table({
            "customer",
            {
                    { "c_id", t::int4()} ,
                    { "c_w_id", t::int4() },
                    { "c_d_id", t::int4() },
                    { "c_x", t::int4() },
            },
    });
    auto t_w = storages->add_table({
            "warehouse",
            {
                    { "w_id", t::int4()} ,
                    { "w_x", t::int4()} ,
            },
    });
    auto i_c = storages->add_index({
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
    auto i_w = storages->add_index({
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

    auto result = compiler()(options(), std::move(r));
    ASSERT_TRUE(result);
}

TEST_F(compiler_test, fix_left_join_cond) {
    auto t_tb1 = storages->add_table({
            "tb1",
            {
                    { "pk", t::int4()} ,
                    { "c1", t::int4()} ,
            },
    });
    auto t_tb2 = storages->add_table({
            "tb2",
            {
                    { "pk", t::int4()} ,
                    { "c2", t::int4()} ,
            },
    });
    auto i_tb1 = storages->add_index({
            t_tb1,
            "i_tb1",
            {
                    t_tb1->columns()[0],
            },
            {},
            {
                    ::yugawara::storage::index_feature::find,
                    ::yugawara::storage::index_feature::scan,
                    ::yugawara::storage::index_feature::unique,
                    ::yugawara::storage::index_feature::primary,
            },
    });
    auto i_tb2 = storages->add_index({
            t_tb2,
            "i_tb2",
            {
                    t_tb2->columns()[0],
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
    "SELECT pk FROM tb1 "
    "LEFT OUTER JOIN tb2 ON tb1.pk = tb2.pk"
    "WHERE tb1.pk = 1"
    */
    relation::graph_type r;

    auto tb1_pk = bindings.stream_variable("tb1_pk");
    auto tb1_c1 = bindings.stream_variable("tb1_c1");
    auto tb2_pk = bindings.stream_variable("tb2_pk");
    auto tb2_c2 = bindings.stream_variable("tb2_c2");
    auto&& in_tb1 = r.insert(relation::scan {
            bindings(*i_tb1),
            {
                    { bindings(t_tb1->columns()[0]), tb1_pk },
                    { bindings(t_tb1->columns()[1]), tb1_c1 },
            },
    });
    auto&& in_tb2 = r.insert(relation::scan {
            bindings(*i_tb2),
            {
                    { bindings(t_tb2->columns()[0]), tb2_pk },
                    { bindings(t_tb2->columns()[1]), tb2_c2 },
            },
    });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            compare(varref(tb1_pk), varref(tb2_pk))
    });

    auto&& filter = r.insert(relation::filter {
            compare(varref(tb2_pk), constant(1))
    });

    auto&& out = r.insert(relation::emit { tb1_pk, tb2_pk });

    in_tb1.output() >> join.left();
    in_tb2.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::index_join);
    opts.runtime_features().erase(runtime_feature::broadcast_exchange);
    opts.runtime_features().erase(runtime_feature::broadcast_join_scan);
    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result);

    dump(result);
}

TEST_F(compiler_test, fix_join_duplicate_cond) {
    auto t_tb1 = storages->add_table({
            "tb1",
            {
                    { "pk", t::int4() },
                    { "c1", t::int4() },
                    { "c2", t::int4() },
            },
    });
    auto t_tb2 = storages->add_table({
            "tb2",
            {
                    { "pk", t::int4() },
                    { "c1", t::int4() },
                    { "c2", t::int4() },
            },
    });
    auto i_tb1 = storages->add_index({
            t_tb1,
            "i_tb1",
            {
                    t_tb1->columns()[0],
            },
            {},
            {
                    ::yugawara::storage::index_feature::find,
                    ::yugawara::storage::index_feature::scan,
                    ::yugawara::storage::index_feature::unique,
                    ::yugawara::storage::index_feature::primary,
            },
    });
    auto i_tb2 = storages->add_index({
            t_tb2,
            "i_tb2",
            {
                    t_tb2->columns()[0],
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
    "SELECT pk FROM tb1 "
    "LEFT OUTER JOIN tb2 ON tb1.c1 = tb2.c1 AND tb1.c1 = tb2.c2"
    "WHERE tb1.pk = 1"
    */
    relation::graph_type r;

    auto tb1_pk = bindings.stream_variable("tb1_pk");
    auto tb1_c1 = bindings.stream_variable("tb1_c1");
    auto tb1_c2 = bindings.stream_variable("tb1_c2");
    auto tb2_pk = bindings.stream_variable("tb2_pk");
    auto tb2_c1 = bindings.stream_variable("tb2_c1");
    auto tb2_c2 = bindings.stream_variable("tb2_c2");
    auto&& in_tb1 = r.insert(relation::scan {
            bindings(*i_tb1),
            {
                    { bindings(t_tb1->columns()[0]), tb1_pk },
                    { bindings(t_tb1->columns()[1]), tb1_c1 },
                    { bindings(t_tb1->columns()[2]), tb1_c2 },
            },
    });
    auto&& in_tb2 = r.insert(relation::scan {
            bindings(*i_tb2),
            {
                    { bindings(t_tb2->columns()[0]), tb2_pk },
                    { bindings(t_tb2->columns()[1]), tb2_c1 },
                    { bindings(t_tb2->columns()[2]), tb2_c2 },
            },
    });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            land(
                    compare(varref(tb1_c1), varref(tb2_c1)),
                    compare(varref(tb1_c1), varref(tb2_c2)))
    });

    auto&& filter = r.insert(relation::filter {
            compare(varref(tb2_pk), constant(1))
    });

    auto&& out = r.insert(relation::emit { tb1_pk, tb2_pk });

    in_tb1.output() >> join.left();
    in_tb2.output() >> join.right();
    join.output() >> filter.input();
    filter.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::index_join);
    opts.runtime_features().erase(runtime_feature::broadcast_exchange);
    opts.runtime_features().erase(runtime_feature::broadcast_join_scan);
    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    dump(result);
}

TEST_F(compiler_test, fix_shuffle_join_key_confuse) {
    auto t_tb1 = storages->add_table({
            "tb1",
            {
                    { "c1", t::int4() },
                    { "c2", t::character { t::varying, {} } },
            },
    });
    auto t_tb2 = storages->add_table({
            "tb2",
            {
                    { "c1", t::int4() },
                    { "c2", t::character { t::varying, {} } },
            },
    });
    auto i_tb1 = storages->add_index({
            t_tb1,
            "i_tb1",
            {},
            {},
            {
                    ::yugawara::storage::index_feature::find,
                    ::yugawara::storage::index_feature::scan,
                    ::yugawara::storage::index_feature::unique,
                    ::yugawara::storage::index_feature::primary,
            },
    });
    auto i_tb2 = storages->add_index({
            t_tb2,
            "i_tb2",
            {},
            {},
            {
                    ::yugawara::storage::index_feature::find,
                    ::yugawara::storage::index_feature::scan,
                    ::yugawara::storage::index_feature::unique,
                    ::yugawara::storage::index_feature::primary,
            },
    });

    /*
     " SELECT tb1.c1, tb1.c2
     * FROM tb1 JOIN tb2
     *   ON  tb1.c1 = tb2.c1
     *   AND tb1.c2 = tb2.c2
     */
    relation::graph_type r;

    auto tb1_c1 = bindings.stream_variable("tb1_c1");
    auto tb1_c2 = bindings.stream_variable("tb1_c2");
    auto tb2_c1 = bindings.stream_variable("tb2_c1");
    auto tb2_c2 = bindings.stream_variable("tb2_c2");
    auto&& in_tb1 = r.insert(relation::scan {
            bindings(*i_tb1),
            {
                    { bindings(t_tb1->columns()[0]), tb1_c1 },
                    { bindings(t_tb1->columns()[1]), tb1_c2 },
            },
    });
    auto&& in_tb2 = r.insert(relation::scan {
            bindings(*i_tb2),
            {
                    { bindings(t_tb2->columns()[0]), tb2_c1 },
                    { bindings(t_tb2->columns()[1]), tb2_c2 },
            },
    });

    auto&& join = r.insert(relation::intermediate::join {
            relation::join_kind::left_outer,
            land(
                    compare(varref(tb1_c1), varref(tb2_c1)),
                    compare(varref(tb1_c2), varref(tb2_c2)))
    });

    auto&& out = r.insert(relation::emit { tb1_c1, tb2_c1 });

    in_tb1.output() >> join.left();
    in_tb2.output() >> join.right();
    join.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::index_join);
    opts.runtime_features().erase(runtime_feature::broadcast_exchange);
    opts.runtime_features().erase(runtime_feature::broadcast_join_scan);
    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);

    dump(result);
}

TEST_F(compiler_test, restricted_feature) {
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto&& in = r.insert(relation::values {
            { c0, c1 },
            {},
    });
    auto&& out = r.insert(relation::emit { c0 });
    in.output() >> out.input();

    auto opts = options();
    opts.restricted_features() += {
            restricted_feature::relation_values
    };
    auto result = compiler()(opts, std::move(r));
    EXPECT_FALSE(result);

    auto diagnostics = result.diagnostics();
    ASSERT_EQ(diagnostics.size(), 1);
    EXPECT_EQ(diagnostics[0].code(), compiler_code::unsupported_feature);
}

TEST_F(compiler_test, fix_complex_index_join) {
    auto t_t00 = storages->add_table({
            "t00",
            {
                    { "k", t::int8() },
                    { "c1", t::int8() },
                    { "c2", t::int8() },
                    { "c3", t::int8() },
            },
    });
    auto i_t00 = storages->add_index({
            t_t00,
            "i_t00",
            {
                    t_t00->columns()[0],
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
     " SELECT COUNT(*)
     * FROM t00
     * JOIN t01 ON t00.k = t01.k
     * JOIN t02 ON t00.k = t02.k
     * ...
     * JOIN t10 ON t00.k = t10.k
     * WHERE
     *   t00.k = 0
     *   t00.c1 = 1 AND
     *   t00.c2 = 2 AND
     *   t00.c3 = 3
     */
    relation::graph_type r;
    auto t00_k = bindings.stream_variable("t00_k");
    auto t00_c1 = bindings.stream_variable("t00_c1");
    auto t00_c2 = bindings.stream_variable("t00_c2");
    auto t00_c3 = bindings.stream_variable("t00_c3");
    auto&& in_t00 = r.insert(relation::scan {
            bindings(*i_t00),
            {
                    { bindings(t_t00->columns()[0]), t00_k },
                    { bindings(t_t00->columns()[1]), t00_c1 },
                    { bindings(t_t00->columns()[2]), t00_c2 },
                    { bindings(t_t00->columns()[3]), t00_c3 },
            },
    });
    optional_ptr left { in_t00.output() };

    constexpr std::size_t join_count = 10;
    for (std::size_t index = 1; index < join_count; ++index) {
        auto t_right = storages->add_table({
                string_builder {}
                    << "t" << std::setw(2) << std::setfill('0') << index
                    << string_builder::to_string,
                {
                        { "k", t::int8() },
                },
        });
        auto i_right = storages->add_index({
                t_right,
                std::string_view {
                        string_builder {}
                                << "i_"
                                << t_right->simple_name()
                                << string_builder::to_string
                },
                {
                        t_right->columns()[0],
                },
                {},
                {
                        ::yugawara::storage::index_feature::find,
                        ::yugawara::storage::index_feature::scan,
                        ::yugawara::storage::index_feature::unique,
                        ::yugawara::storage::index_feature::primary,
                },
        });
        auto right_k = bindings.stream_variable("right_k");
        auto&& in_right = r.insert(relation::scan {
                bindings(*i_right),
                {
                        { bindings(t_right->columns()[0]), right_k },
                },
        });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(varref(t00_k), varref(right_k))
        });
        *left >> join.left();
        in_right.output() >> join.right();
        left.reset(join.output());
    }

    auto&& filter = r.insert(relation::filter {
            land(
                    compare(varref(t00_k), constant(0)),
                    land(
                            compare(varref(t00_c1), constant(1)),
                            land(
                                    compare(varref(t00_c2), constant(2)),
                                    compare(varref(t00_c3), constant(3))))
            )
    });

    auto agg_count = bindings.stream_variable("agg_count");
    auto&& aggregate = r.insert(relation::intermediate::aggregate {
            {},
            {
                    {
                            bindings.aggregate_function({
                                    1,
                                    "count",
                                    t::int8 {},
                                    {},
                                    true,
                            }),
                            {},
                            agg_count,
                    },
            },
    });

    auto prj_count = bindings.stream_variable("count");
    auto&& project = r.insert(relation::project {
            {
                    relation::project::column { varref {agg_count }, prj_count },
            },
    });

    auto&& out = r.insert(relation::emit { prj_count });

    *left >> filter.input();
    filter.output() >> aggregate.input();
    aggregate.output() >> project.input();
    project.output() >> out.input();

    auto opts = options();
    opts.runtime_features().erase(runtime_feature::index_join_scan);
    opts.runtime_features().erase(runtime_feature::broadcast_exchange);
    opts.runtime_features().erase(runtime_feature::broadcast_join_scan);
    auto result = compiler()(opts, std::move(r));
    ASSERT_TRUE(result) << diagnostics(result);
    ASSERT_EQ(result.statement().kind(), statement::execute::tag);

    auto&& stmt = downcast<statement::execute>(result.statement());
    EXPECT_EQ(stmt.execution_plan().size(), 3);

    dump(result);
}

TEST_F(compiler_test, feat_apply) {
    /*
     * SELECT t0.c2, tx.x1
     * FROM t0
     * APPLY tvf(t0.c1) AS tx
     * =>
     * r0:scan t0 -> (c0, c1, c2)
     * r1:apply tvf(c1) -> (0:x0, 1:x1, 2:x2)
     * r2:emit c2, x1
     * =>
     * r0:scan t0 -> (c1, c2)
     * r1:apply tvf(c1) -> (1:x1)
     * r2:emit c2, x1
     */
    relation::graph_type r;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = r.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto&& tvf = bindings.function({
            function::declaration::minimum_user_function_id + 1,
            "tvf",
            ::takatori::type::table {
                    { "x0", ::takatori::type::int8 {} },
                    { "x1", ::takatori::type::int8 {} },
                    { "x2", ::takatori::type::int8 {} },
            },
            {
                    ::takatori::type::int8 {},
            },
            {
                    function::function_feature::table_valued_function,
            },
    });
    auto x0 = bindings.stream_variable("x0");
    auto x1 = bindings.stream_variable("x1");
    auto x2 = bindings.stream_variable("x2");
    auto& r1 = r.insert(relation::apply {
            tvf,
            {
                    scalar::variable_reference { c1 },
            },
            {
                    { 0, x0 },
                    { 1, x1 },
                    { 2, x2 },
            },
    });
    auto&& r2 = r.insert(relation::emit {
            c2,
            x1,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto result = compiler()(options(), std::move(r));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    /*
     * p0:
     *   r0:scan t0 -> (c1, c2)
     *   r1:apply tvf(c1) -> (1:x1)
     *   r2:emit c2, x1
     */
    ASSERT_EQ(c.execution_plan().size(), 1);
    auto&& p0 = find(c.execution_plan(), r0);

    ASSERT_EQ(p0.operators().size(), 3);
    ASSERT_TRUE(p0.operators().contains(r0));
    ASSERT_TRUE(p0.operators().contains(r1));
    ASSERT_TRUE(p0.operators().contains(r2));

    ASSERT_EQ(r0.columns().size(), 2);
    EXPECT_EQ(r0.columns()[0].source(), bindings(t0c1));
    EXPECT_EQ(r0.columns()[1].source(), bindings(t0c2));
    auto&& c1p0 = r0.columns()[0].destination();
    auto&& c2p0 = r0.columns()[1].destination();

    ASSERT_EQ(r1.arguments().size(), 1);
    EXPECT_EQ(r1.arguments()[0], scalar::variable_reference { c1p0 });

    ASSERT_EQ(r1.columns().size(), 1);
    auto&& r1c1 = r1.columns()[0];
    EXPECT_EQ(r1c1.position(), 1);

    ASSERT_EQ(r2.columns().size(), 2);
    EXPECT_EQ(r2.columns()[0], c2p0);
    EXPECT_EQ(r2.columns()[1], r1c1.variable());

    dump(result);
}

TEST_F(compiler_test, feat_cte) {
    /*
     * WITH q0 AS (TABLE t0)
     * TABLE q0
     * =>
     * r1: {
     *     r0:scan t0
     *     =>
     * }
     * r2: emit (c0)
     * =>
     * r0:scan t0
     * r2:emit c0'
     */
    relation::graph_type subgragh;
    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    subgragh.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto c4 = bindings.stream_variable("c4");
    auto& r1 = graph.insert(extension::relation::subquery {
            std::move(subgragh),
            {
                    { c0, c4 },
            },
    });
    auto&& r2 = graph.insert(relation::emit {
            c4,
    });
    r1.output() >> r2.input();

    auto result = compiler()(options(), std::move(graph));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    /*
     * p0:
     *   r0:scan t0 -> (c0)
     *   r2:emit x0
     */
    ASSERT_EQ(c.execution_plan().size(), 1);
    auto&& p0 = find(c.execution_plan(), r2);

    ASSERT_EQ(p0.operators().size(), 2);
    ASSERT_TRUE(p0.operators().contains(r2));
    auto&& r0 = next<relation::scan>(r2.input());

    ASSERT_EQ(r0.columns().size(), 1);
    EXPECT_EQ(r0.columns()[0].source(), bindings(t0c0));
    auto&& c1p0 = r0.columns()[0].destination();

    ASSERT_EQ(r2.columns().size(), 1);
    EXPECT_EQ(r2.columns()[0], c1p0);

    dump(result);
}

TEST_F(compiler_test, fix_external_variable_inlining) {
    /*
     * SELECT c0, :q0 FROM t0
     * =>
     * r0:scan t0 (c0, c1, c2)
     * r1:project (x0=c0, x1=:q0)
     * r2:emit (x0, x1)
     * =>
     * r0:scan t0 (c0)
     * r1:project (x1=:q0)
     * r2:emit (c0, x1)
     */
    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto q0 = bindings.external_variable(variable::declaration {
            "q0",
            t::int4 {},
    });
    auto x0 = bindings.stream_variable("x0");
    auto x1 = bindings.stream_variable("x1");
    auto& r1 = graph.insert(relation::project {
            {
                    relation::project::column {
                            x0,
                            scalar::variable_reference { c0 },
                    },
                    relation::project::column {
                            x1,
                            scalar::variable_reference { q0 },
                    },
            },
    });
    auto&& r2 = graph.insert(relation::emit {
            x0,
            x1,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto opts = options();
    opts.enable_external_variable_inlining() = false;
    auto result = compiler()(opts, std::move(graph));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    /*
     * p0:
     *   r0:scan t0 (c0)
     *   r1:project (x1=:q0)
     *   r2:emit c0, x1
     */
    ASSERT_EQ(c.execution_plan().size(), 1);
    auto&& p0 = find(c.execution_plan(), r0);

    ASSERT_EQ(p0.operators().size(), 3);
    ASSERT_TRUE(p0.operators().contains(r0));
    ASSERT_TRUE(p0.operators().contains(r1));
    ASSERT_TRUE(p0.operators().contains(r2));

    ASSERT_EQ(r0.columns().size(), 1);
    EXPECT_EQ(r0.columns()[0].source(), bindings(t0c0));
    auto&& c1p0 = r0.columns()[0].destination();

    ASSERT_EQ(r1.columns().size(), 1);
    auto&& x1p0 = r1.columns()[0].variable();
    EXPECT_EQ(r1.columns()[0].value(), scalar::variable_reference { q0 });

    ASSERT_EQ(r2.columns().size(), 2);
    EXPECT_EQ(r2.columns()[0], c1p0);
    EXPECT_EQ(r2.columns()[1], x1p0);

    dump(result);
}

TEST_F(compiler_test, operation_location_query_inlined_external_variable) {
    /*
     * SELECT :q0 FROM t0, with inlining external variables
     * =>
     * r0:scan t0 -> r2:emit (:q0)
     */
    auto query = std::make_shared<mock_symbol_location_query>();
    query->all = { 0, 7 };
    query->tables.emplace(t0.get(), location_id_set_type { 0, 7 });
    auto q0_decl = std::make_shared<variable::declaration>(variable::declaration {
            "q0",
            t::int4 {},
    });
    query->variables.emplace(q0_decl.get(), location_id_set_type { 7 });

    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto&& r0 = graph.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
            },
    });
    auto q0 = bindings.external_variable(q0_decl);
    auto x1 = bindings.stream_variable("x1");
    auto& r1 = graph.insert(relation::project {
            {
                    relation::project::column {
                            x1,
                            scalar::variable_reference { q0 },
                    },
            },
    });
    auto&& r2 = graph.insert(relation::emit {
            x1,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto opts = options();
    opts.enable_external_variable_inlining() = true;
    opts.symbol_location_query() = query;
    auto result = compiler()(opts, std::move(graph));
    ASSERT_TRUE(result) << diagnostics(result);
    ASSERT_TRUE(result.operation_location_query());
    auto&& locations = *result.operation_location_query();

    // the emit refers the external variable directly
    ASSERT_EQ(r2.columns().size(), 1);
    EXPECT_EQ(r2.columns()[0].source(), q0);

    // the emit can be executed only in the location of the external variable
    auto&& stmt = downcast<statement::execute>(result.statement());
    auto&& p = find(stmt.execution_plan(), r2);
    EXPECT_EQ(locations.find(p), (location_id_set_type { 7 }));
}

TEST_F(compiler_test, feat_scalar_subquery_no_broadcast) {
    // disable broadcast joins
    runtime_features.erase(runtime_feature::broadcast_exchange);

    /*
     * SELECT
     *   (VALUES(1) AS rv(cv)),
     *   t0.c0
     * FROM t0
     * =>
     * scan[t0(c0, c1, c2)] --\
     *                         join -- project[cv->c3] -- emit[c3, c0]
     * values[->cv] ----------/
     * =>
     * p0:
     *   scan[t0(c0)]:rs -- offer:o0
     * p1:
     *   values[->cv]:rv -- offer:o1
     * p2:
     *   take_cogroup:t0 -- join_group:j0 -- emit[cv, c0]:e0
     * plan:
     *   p0 -- group:g0 --\
     *                     p2
     *   p1 -- group:g0 --/
     */
    relation::graph_type subgraph;
    auto cv = bindings.stream_variable("cv");
    auto&& rv = subgraph.insert(relation::values {
            {
                    cv,
            },
            {
                    { constant(1) },
            },
    });

    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto c3 = bindings.stream_variable("c3");
    auto&& r1 = graph.insert(relation::project {
            {
                    relation::project::column {
                            extension::scalar::subquery {
                                    std::move(subgraph),
                                    cv,
                            },
                            c3,
                    },
            },
    });
    auto&& r2 = graph.insert(relation::emit {
            c3,
            c0,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto result = compiler()(options(), std::move(graph));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    ASSERT_EQ(c.execution_plan().size(), 5); // 3-processes and 2-exchanges
    auto&& p0 = find(c.execution_plan(), r0);
    auto&& p1 = find(c.execution_plan(), rv);
    auto&& p2 = find(c.execution_plan(), r2);
    ASSERT_EQ(p0.downstreams().size(), 1);
    ASSERT_EQ(p1.downstreams().size(), 1);
    ASSERT_EQ(p2.upstreams().size(), 2);

    // p0
    ASSERT_EQ(p0.operators().size(), 2);
    auto&& o0 = next<relation::step::offer>(r0.output());
    auto&& g0 = resolve<plan::group>(o0.destination());
    ASSERT_EQ(g0.group_keys().size(), 0);

    // p1
    ASSERT_EQ(p1.operators().size(), 2);
    auto&& o1 = next<relation::step::offer>(rv.output());
    auto&& g1 = resolve<plan::group>(o1.destination());
    ASSERT_EQ(g1.group_keys().size(), 0);

    // p2
    ASSERT_EQ(p2.operators().size(), 3);
    auto&& j0 = next<relation::step::join>(r2.input());
    auto&& t0 = next<relation::step::take_cogroup>(j0.input());

    ASSERT_EQ(t0.groups().size(), 2);
    auto&& t0g0 = t0.groups()[0];
    auto&& t0g1 = t0.groups()[1];
    EXPECT_EQ(resolve<plan::group>(t0g0.source()), g0);
    EXPECT_EQ(resolve<plan::group>(t0g1.source()), g1);

    ASSERT_EQ(t0g0.columns().size(), 1);
    auto&& c0m = t0g0.columns()[0].destination();

    ASSERT_EQ(t0g1.columns().size(), 1);
    auto&& cvm = t0g1.columns()[0].destination();

    EXPECT_EQ(j0.operator_kind(), relation::join_kind::left_outer_at_most_one);
    EXPECT_FALSE(j0.condition());

    ASSERT_EQ(r2.columns().size(), 2);
    EXPECT_EQ(r2.columns()[0], cvm);
    EXPECT_EQ(r2.columns()[1], c0m);

    dump(result);
}

TEST_F(compiler_test, feat_exists_filter_no_broadcast) {
    // disable broadcast joins
    runtime_features.erase(runtime_feature::broadcast_exchange);

    /*
     * SELECT
     *   t0.c0
     * FROM t0
     * WHERE EXISTS (VALUES (1) AS rv(cv))
     * =>
     * scan[t0(c0, c1, c2)] --\
     *                         join -- emit[c0]
     * values[->cv] ----------/
     * =>
     * p0:
     *   scan[t0(c0)]:rs -- offer:o0
     * p1:
     *   values[]:rv -- offer:o1
     * p2:
     *   take_cogroup:t0 -- join_group:j0 -- emit[c0]:e0
     * plan:
     *   p0 -- group:g0 --\
     *                     p2
     *   p1 -- group:g0 --/
     */
    relation::graph_type subgraph;
    auto cv = bindings.stream_variable("cv");
    auto&& rv = subgraph.insert(relation::values {
            {
                    cv,
            },
            {
                    { constant(1) },
            },
    });

    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto&& r1 = graph.insert(relation::filter {
            extension::scalar::exists { std::move(subgraph) },
    });
    auto&& r2 = graph.insert(relation::emit {
            c0,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto result = compiler()(options(), std::move(graph));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    ASSERT_EQ(c.execution_plan().size(), 5); // 3-processes and 2-exchanges
    auto&& p0 = find(c.execution_plan(), r0);
    auto&& p1 = find(c.execution_plan(), rv);
    auto&& p2 = find(c.execution_plan(), r2);
    ASSERT_EQ(p0.downstreams().size(), 1);
    ASSERT_EQ(p1.downstreams().size(), 1);
    ASSERT_EQ(p2.upstreams().size(), 2);

    // p0
    ASSERT_EQ(p0.operators().size(), 2);
    auto&& o0 = next<relation::step::offer>(r0.output());
    auto&& g0 = resolve<plan::group>(o0.destination());
    ASSERT_EQ(g0.group_keys().size(), 0);

    // p1
    ASSERT_EQ(p1.operators().size(), 2);
    auto&& o1 = next<relation::step::offer>(rv.output());
    auto&& g1 = resolve<plan::group>(o1.destination());
    ASSERT_EQ(g1.group_keys().size(), 0);

    // p2
    ASSERT_EQ(p2.operators().size(), 3);
    auto&& j0 = next<relation::step::join>(r2.input());
    auto&& t0 = next<relation::step::take_cogroup>(j0.input());

    ASSERT_EQ(t0.groups().size(), 2);
    auto&& t0g0 = t0.groups()[0];
    auto&& t0g1 = t0.groups()[1];
    EXPECT_EQ(resolve<plan::group>(t0g0.source()), g0);
    EXPECT_EQ(resolve<plan::group>(t0g1.source()), g1);

    ASSERT_EQ(t0g0.columns().size(), 1);
    auto&& c0m = t0g0.columns()[0].destination();

    ASSERT_EQ(t0g1.columns().size(), 0);

    EXPECT_EQ(j0.operator_kind(), relation::join_kind::semi);
    EXPECT_FALSE(j0.condition());

    ASSERT_EQ(r2.columns().size(), 1);
    EXPECT_EQ(r2.columns()[0], c0m);

    dump(result);
}

TEST_F(compiler_test, feat_quantified_compare_filter) {
    /*
     * SELECT
     *   t0.c1
     * FROM t0
     * WHERE t0.c0 IN (VALUES (1) AS rv(cv))
     * =>
     * scan[t0(c0, c1, c2)] --\
     *                         join -- emit[c0]
     * values[->cv] ----------/
     * =>
     * p0:
     *   scan[t0(c0, c1)]:rs -- offer[c0, c1]:o0
     * p1:
     *   values[cv]:rv -- offer[cv]:o1
     * p2:
     *   take_cogroup:t0 -- join_group[]:j0 -- emit[c0]:e0
     * plan:
     *   p0 -- group[c0]:g0 --\
     *                         p2
     *   p1 -- group[cv]:g0 --/
     */
    relation::graph_type subgraph;
    auto cv = bindings.stream_variable("cv");
    auto&& rv = subgraph.insert(relation::values {
            {
                    cv,
            },
            {
                    { constant(1) },
            },
    });

    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto&& r1 = graph.insert(relation::filter {
            extension::scalar::quantified_compare {
                    scalar::comparison_operator::equal,
                    scalar::quantifier::any,
                    scalar::variable_reference { c0 },
                    std::move(subgraph),
                    cv,
            },
    });
    auto&& r2 = graph.insert(relation::emit {
            c1,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto result = compiler()(options(), std::move(graph));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    ASSERT_EQ(c.execution_plan().size(), 5); // 3-processes and 2-exchanges
    auto&& p0 = find(c.execution_plan(), r0);
    auto&& p1 = find(c.execution_plan(), rv);
    auto&& p2 = find(c.execution_plan(), r2);
    ASSERT_EQ(p0.downstreams().size(), 1);
    ASSERT_EQ(p1.downstreams().size(), 1);
    ASSERT_EQ(p2.upstreams().size(), 2);

    // p0
    ASSERT_EQ(p0.operators().size(), 2);
    auto&& o0 = next<relation::step::offer>(r0.output());
    auto&& g0 = resolve<plan::group>(o0.destination());

    ASSERT_EQ(r0.columns().size(), 2);
    EXPECT_EQ(r0.columns()[0].source(), bindings(t0c0));
    EXPECT_EQ(r0.columns()[1].source(), bindings(t0c1));
    auto&& p0c0 = r0.columns()[0].destination();
    auto&& p0c1 = r0.columns()[1].destination();

    ASSERT_EQ(o0.columns().size(), 3);
    auto&& g0c0 = find_destination(p0c0, o0.columns());
    auto&& g0c1 = find_destination(p0c1, o0.columns());
    auto&& g0c0k = find_destination(p0c0, o0.columns(), 1);

    ASSERT_EQ(g0.group_keys().size(), 1);
    EXPECT_EQ(g0.group_keys()[0], g0c0k);

    ASSERT_EQ(g0.columns().size(), 2);
    EXPECT_EQ(g0.columns()[0], g0c0);
    EXPECT_EQ(g0.columns()[1], g0c1);

    // p1
    ASSERT_EQ(p1.operators().size(), 2);
    auto&& o1 = next<relation::step::offer>(rv.output());
    auto&& g1 = resolve<plan::group>(o1.destination());

    ASSERT_EQ(rv.columns().size(), 1);
    auto&& p1cv = rv.columns()[0];

    ASSERT_EQ(o1.columns().size(), 2);
    auto&& g1cv = find_destination(p1cv, o1.columns());
    auto&& g1cvk = find_destination(p1cv, o1.columns(), 1);

    ASSERT_EQ(g1.group_keys().size(), 1);
    EXPECT_EQ(g1.group_keys()[0], g1cvk);

    ASSERT_EQ(g1.columns().size(), 1);
    EXPECT_EQ(g1.columns()[0], g1cv);

    // p2
    ASSERT_EQ(p2.operators().size(), 3);
    auto&& j0 = next<relation::step::join>(r2.input());
    auto&& t0 = next<relation::step::take_cogroup>(j0.input());

    ASSERT_EQ(t0.groups().size(), 2);
    auto&& t0g0 = t0.groups()[0];
    auto&& t0g1 = t0.groups()[1];
    EXPECT_EQ(resolve<plan::group>(t0g0.source()), g0);
    EXPECT_EQ(resolve<plan::group>(t0g1.source()), g1);

    ASSERT_EQ(t0g0.columns().size(), 2);
    auto&& p2c0 = find_destination(g0c0, t0g0.columns());
    auto&& p2c1 = find_destination(g0c1, t0g0.columns());

    ASSERT_EQ(t0g1.columns().size(), 1);
    auto&& p2cv = find_destination(g1cv, t0g1.columns());

    EXPECT_EQ(j0.operator_kind(), relation::join_kind::semi);

    EXPECT_EQ(j0.condition(), compare(p2c0, p2cv));

    ASSERT_EQ(r2.columns().size(), 1);
    EXPECT_EQ(r2.columns()[0], p2c1);

    dump(result);
}

TEST_F(compiler_test, feat_scalar_subquery_correlation) {
    /*
     * SELECT
     *   (VALUES(t0.c0) AS rv(cv)),
     * FROM t0
     * =>
     *                                   +-- *1 --+
     *                                  /          \
     * scan[t0(c0, c1, c2)] -- buffer -+------------+- join -- project[cv->c3] -- emit[c3, c0]
     *
     * *1:
     * ~~ escape[c1->p0]:e1 -- distinct[p0] -- escape[p0->x0]:e1 -- project[x0->cv]:j0 ~~
     * =>
     * p0:
     *   scan[t0(c0)]:r0 -- buffer:b0 --+-- offer:o0 => g0
     *                                  |
     *                                  +-- offer:o1 => g1
     *
     * p1:
     *   g0 => take_group:t0 -- flatten:f0 -- offer:o2 => g2
     *
     * p2:
     *   (left:g2, right:g1) => take_cogroup:t1 -- join_group:j0 -- emit[cv, c0]:r2
     *
     * plan:
     *   p0 --+-- group:g0 --------------------+-- p2
     *        |                                |
     *        +-- group:g1 -- p1 -- group:g2 --+
     */
    relation::graph_type subgraph;
    auto cv = bindings.stream_variable("cv");
    auto c0p = bindings.stream_variable("c0p");
    subgraph.insert(relation::values {
            {
                    cv,
            },
            {
                    { varref(c0p) },
            },
    });

    relation::graph_type graph;
    auto c0 = bindings.stream_variable("c0");
    auto c1 = bindings.stream_variable("c1");
    auto c2 = bindings.stream_variable("c2");
    auto&& r0 = graph.insert(relation::scan {
            bindings(*i0),
            {
                    { bindings(t0c0), c0 },
                    { bindings(t0c1), c1 },
                    { bindings(t0c2), c2 },
            },
    });
    auto c3 = bindings.stream_variable("c3");
    auto&& r1 = graph.insert(relation::project {
            {
                    relation::project::column {
                            extension::scalar::subquery {
                                    std::move(subgraph),
                                    {
                                            { c0, c0p },
                                    },
                                    cv,
                            },
                            c3,
                    },
            },
    });
    auto&& r2 = graph.insert(relation::emit {
            c3,
            c0,
    });
    r0.output() >> r1.input();
    r1.output() >> r2.input();

    auto result = compiler()(options(), std::move(graph));
    ASSERT_TRUE(result);

    auto&& c = downcast<statement::execute>(result.statement());

    ASSERT_EQ(c.execution_plan().size(), 6); // 3-processes and 6-exchanges
    auto&& p0 = find(c.execution_plan(), r0);
    ASSERT_EQ(p0.upstreams().size(), 0);
    ASSERT_EQ(p0.downstreams().size(), 2);

    auto&& p1 = find(c.execution_plan(), [](auto&& expr) { return expr.kind() == relation::expression_kind::flatten_group; });
    ASSERT_EQ(p1.upstreams().size(), 1);
    ASSERT_EQ(p1.downstreams().size(), 1);

    auto&& p2 = find(c.execution_plan(), r2);
    ASSERT_EQ(p2.upstreams().size(), 2);
    ASSERT_EQ(p2.downstreams().size(), 0);

    // p0
    ASSERT_EQ(p0.operators().size(), 4);
    auto&& b0 = next<relation::buffer>(r0.output());
    ASSERT_EQ(b0.size(), 2);
    auto&& o0 = next<relation::step::offer>(b0.output_ports()[0]);
    auto&& o1 = next<relation::step::offer>(b0.output_ports()[1]);

    auto&& g0 = resolve<plan::group>(o0.destination());
    ASSERT_EQ(g0.group_keys().size(), 1);

    auto&& g1 = resolve<plan::group>(o1.destination());
    ASSERT_EQ(g0.group_keys().size(), 1);

    // p1
    ASSERT_EQ(p1.operators().size(), 3);
    auto&& t0 = head<relation::step::take_group>(p1.operators());
    ASSERT_EQ(resolve<plan::group>(t0.source()), g1);

    auto&& f0 = next<relation::step::flatten>(t0.output());
    auto&& o2 = next<relation::step::offer>(f0.output());

    auto&& g2 = resolve<plan::group>(o2.destination());
    ASSERT_EQ(g2.group_keys().size(), 1);

    // p2
    ASSERT_EQ(p2.operators().size(), 3);
    auto&& t1 = head<relation::step::take_cogroup>(p2.operators());
    auto&& j0 = next<relation::step::join>(t1.output());
    EXPECT_GT(j0.output(), r2.input());

    ASSERT_EQ(t1.groups().size(), 2);
    EXPECT_EQ(resolve<plan::group>(t1.groups()[0].source()), g0);
    EXPECT_EQ(resolve<plan::group>(t1.groups()[1].source()), g2);

    ASSERT_EQ(t1.groups()[0].columns().size(), 1);
    auto&& c0m = t1.groups()[0].columns()[0].destination();

    ASSERT_EQ(t1.groups()[1].columns().size(), 1);
    auto&& cvm = t1.groups()[1].columns()[0].destination();

    EXPECT_EQ(j0.operator_kind(), relation::join_kind::left_outer_at_most_one);
    EXPECT_FALSE(j0.condition());

    ASSERT_EQ(r2.columns().size(), 2);
    EXPECT_EQ(r2.columns()[0], cvm);
    EXPECT_EQ(r2.columns()[1], c0m);

    dump(result);
}

TEST_F(compiler_test, search_key_restriction) {
    // SELECT C0 FROM T0 WHERE C0 = CAST(1 AS INT8)
    storages->add_index({ t0, "X0", { t0c0 } });
    for (bool restricted : { false, true }) {
        relation::graph_type r;
        auto c0 = bindings.stream_variable("c0");
        auto&& in = r.insert(relation::scan {
                bindings(*i0),
                {
                        { bindings(t0c0), c0 },
                },
        });
        auto&& filter = r.insert(relation::filter {
                compare(varref(c0), scalar::cast { t::int8(), scalar::cast_loss_policy::ignore, constant(1) }),
        });
        auto&& out = r.insert(relation::emit { c0 });
        in.output() >> filter.input();
        filter.output() >> out.input();

        auto opts = options();
        if (restricted) {
            opts.search_key_restriction() = [](auto&& key, auto&& value) {
                return key.kind() == ::takatori::type::type_kind::int4
                        && value.kind() == ::takatori::type::type_kind::int8;
            };
        }
        auto result = compiler()(opts, std::move(r));
        ASSERT_TRUE(result);

        auto&& c = downcast<statement::execute>(result.statement());
        ASSERT_EQ(c.execution_plan().size(), 1);
        auto&& p0 = find(c.execution_plan(), out);
        bool found = std::any_of(p0.operators().begin(), p0.operators().end(), [](auto&& expr) {
            return expr.kind() == relation::expression_kind::find;
        });
        EXPECT_EQ(found, !restricted);
    }
}

TEST_F(compiler_test, optimizer_hints) {
    // SELECT T0.C0, T1.C0 FROM T0 INNER JOIN <hint> T1 ON T0.C0 = T1.C0
    using hint_type = relation::intermediate::join_hint;
    using hint_kind = relation::intermediate::join_hint_kind;
    auto t1 = storages->add_table({
            "T1",
            {
                    { "C0", t::int4() },
            },
    });
    auto&& t1c0 = t1->columns()[0];
    auto i1 = storages->add_index({ t1, "I1", });
    storages->add_index({ t1, "X1", { t1c0 } });

    auto is_index_join = [&](compiler_options const& opts, std::optional<hint_type> hint) {
        relation::graph_type r;
        auto cl0 = bindings.stream_variable("cl0");
        auto cr0 = bindings.stream_variable("cr0");
        auto&& inl = r.insert(relation::scan { bindings(*i0), { { bindings(t0c0), cl0 } } });
        auto&& inr = r.insert(relation::scan { bindings(*i1), { { bindings(t1c0), cr0 } } });
        auto&& join = r.insert(relation::intermediate::join {
                relation::join_kind::inner,
                compare(cl0, cr0),
        });
        join.hint() = std::move(hint);
        auto&& out = r.insert(relation::emit { cl0, cr0 });
        inl.output() >> join.left();
        inr.output() >> join.right();
        join.output() >> out.input();

        auto result = compiler()(opts, std::move(r));
        EXPECT_TRUE(result) << diagnostics(result);
        auto&& c = downcast<statement::execute>(result.statement());
        auto&& p = find(c.execution_plan(), out);
        return std::any_of(p.operators().begin(), p.operators().end(), [](auto&& expr) {
            return expr.kind() == relation::join_find::tag || expr.kind() == relation::join_scan::tag;
        });
    };

    // without broadcast joins, which also use join_find
    runtime_features.erase(runtime_feature::broadcast_exchange);
    auto opts = options();
    EXPECT_TRUE(is_index_join(opts, {}));
    EXPECT_TRUE(is_index_join(opts, hint_type { hint_kind::index_join }));
    EXPECT_FALSE(is_index_join(opts, hint_type { hint_kind::shuffle_join }));

    opts.enable_optimizer_hints() = false;
    EXPECT_TRUE(is_index_join(opts, hint_type { hint_kind::shuffle_join }));

    // the hints do not enable the features
    opts.enable_optimizer_hints() = true;
    opts.runtime_features().erase(runtime_feature::index_join);
    EXPECT_FALSE(is_index_join(opts, hint_type { hint_kind::index_join }));
}

} // namespace yugawara
