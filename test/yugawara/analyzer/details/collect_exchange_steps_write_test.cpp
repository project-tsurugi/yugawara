#include <yugawara/analyzer/details/collect_exchange_steps.h>

#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include <takatori/type/primitive.h>

#include <takatori/relation/find.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/join_scan.h>
#include <takatori/relation/project.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/write.h>

#include <takatori/relation/intermediate/aggregate.h>
#include <takatori/relation/intermediate/distinct.h>
#include <takatori/relation/intermediate/join.h>
#include <takatori/relation/intermediate/limit.h>
#include <takatori/relation/intermediate/union.h>

#include <takatori/relation/step/offer.h>
#include <takatori/relation/step/take_flat.h>

#include <takatori/plan/forward.h>
#include <takatori/plan/graph.h>
#include <takatori/plan/group.h>

#include <yugawara/binding/factory.h>
#include <yugawara/extension/relation/fence.h>
#include <yugawara/storage/configurable_provider.h>
#include <yugawara/type/repository.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

/// @brief tests for isolating `write` operators from the operators which read the same table.
class collect_exchange_steps_write_test : public ::testing::Test {
protected:
    using write_kind = relation::write_kind;

    type::repository types;
    binding::factory bindings;
    storage::configurable_provider storages;

    // CREATE TABLE T (K INT PRIMARY KEY, G INT, V INT)
    std::shared_ptr<storage::table> t = storages.add_table({
            "T",
            {
                    { "K", t::int4() },
                    { "G", t::int4() },
                    { "V", t::int4() },
            },
    });
    descriptor::variable tk = bindings(t->columns()[0]);
    descriptor::variable tg = bindings(t->columns()[1]);
    descriptor::variable tv = bindings(t->columns()[2]);
    std::shared_ptr<storage::index> t_primary = storages.add_index({
            t,
            "T",
            { t->columns()[0] },
            {},
            {
                    storage::index_feature::primary,
                    storage::index_feature::find,
                    storage::index_feature::scan,
                    storage::index_feature::unique,
            },
    });

    // CREATE INDEX T_G ON T (G)
    std::shared_ptr<storage::index> t_secondary = storages.add_index({
            t,
            "T_G",
            { t->columns()[1] },
            {},
            {
                    storage::index_feature::find,
                    storage::index_feature::scan,
            },
    });

    // CREATE TABLE U (K INT PRIMARY KEY, V INT)
    std::shared_ptr<storage::table> u = storages.add_table({
            "U",
            {
                    { "K", t::int4() },
                    { "V", t::int4() },
            },
    });
    descriptor::variable uk = bindings(u->columns()[0]);
    descriptor::variable uv = bindings(u->columns()[1]);
    std::shared_ptr<storage::index> u_primary = storages.add_index({
            u,
            "U",
            { u->columns()[0] },
            {},
            {
                    storage::index_feature::primary,
                    storage::index_feature::find,
                    storage::index_feature::scan,
                    storage::index_feature::unique,
            },
    });

    descriptor::variable k = bindings.stream_variable("k");
    descriptor::variable g = bindings.stream_variable("g");
    descriptor::variable v = bindings.stream_variable("v");
    descriptor::variable x = bindings.stream_variable("x");
    descriptor::variable y = bindings.stream_variable("y");
    relation::graph_type r;
    plan::graph_type p;
    step_plan_builder_options options;

    relation::scan& scan_t() {
        return r.insert(relation::scan {
                bindings(*t_primary),
                {
                        { tk, k },
                        { tg, g },
                        { tv, v },
                },
        });
    }

    relation::scan& scan_u() {
        return r.insert(relation::scan {
                bindings(*u_primary),
                {
                        { uk, x },
                        { uv, y },
                },
        });
    }

    // looks up T by the given key
    relation::join_find& join_find_t(descriptor::variable const& key, relation::join_kind kind, bool columns = false) {
        std::vector<relation::join_find::column> mappings {};
        if (columns) {
            mappings.emplace_back(tk, k);
        }
        std::vector<relation::join_find::key> keys {};
        keys.emplace_back(tk, varref { key });
        return r.insert(relation::join_find {
                kind,
                bindings(*t_primary),
                std::move(mappings),
                std::move(keys),
                nullptr,
        });
    }

    // DELETE FROM T
    relation::write& delete_t() {
        return r.insert(relation::write {
                write_kind::delete_,
                bindings(*t_primary),
                {
                        { k, tk },
                },
                {},
        });
    }

    // UPDATE T SET <column> = <source>
    relation::write& update_t(descriptor::variable const& source, descriptor::variable const& column) {
        return r.insert(relation::write {
                write_kind::update,
                bindings(*t_primary),
                {
                        { k, tk },
                },
                {
                        { source, column },
                },
        });
    }

    // INSERT INTO T (K, V)
    relation::write& insert_t(descriptor::variable const& key, descriptor::variable const& value) {
        return r.insert(relation::write {
                write_kind::insert,
                bindings(*t_primary),
                {
                        { key, tk },
                        { value, tv },
                },
                {
                        { key, tk },
                        { value, tv },
                },
        });
    }

    relation::intermediate::limit& limit(std::vector<relation::intermediate::limit::sort_key> sort_keys = {}) {
        return r.insert(relation::intermediate::limit {
                {},
                std::move(sort_keys),
                relation::intermediate::limit::row_slice_type { {}, 10 },
        });
    }

    std::vector<plan::forward const*> forwards() const {
        std::vector<plan::forward const*> result {};
        for (auto&& step : p) {
            if (step.kind() == plan::forward::tag) {
                result.emplace_back(std::addressof(downcast<plan::forward>(step)));
            }
        }
        return result;
    }

    // the write is not isolated by forward exchanges
    void expect_no_forwards() {
        collect_exchange_steps(r, p, options);
        EXPECT_TRUE(forwards().empty());
    }

    // a blocking forward exchange is inserted just before the write
    void expect_inserted(relation::write& w, std::size_t rest = 0) {
        collect_exchange_steps(r, p, options);
        ASSERT_TRUE(w.input().opposite());
        ASSERT_EQ(w.input().opposite()->owner().kind(), relation::step::take_flat::tag);
        auto&& take = next<relation::step::take_flat>(w.input());
        auto&& exchange = resolve<plan::forward>(take.source());
        EXPECT_TRUE(exchange.blocking());
        EXPECT_FALSE(exchange.row_slice());
        EXPECT_TRUE(exchange.ordering().empty());
        ASSERT_EQ(forwards().size(), rest + 1);
        for (auto* other : forwards()) {
            if (other != std::addressof(exchange)) {
                EXPECT_FALSE(other->blocking());
            }
        }
    }

    // there is just one forward exchange, which was not inserted for the write
    void expect_existing_forward(bool blocking) {
        collect_exchange_steps(r, p, options);
        ASSERT_EQ(forwards().size(), 1);
        EXPECT_EQ(forwards().front()->blocking(), blocking);
    }
};

TEST_F(collect_exchange_steps_write_test, insert_from_other_table) {
    // scan(U) - insert(T)
    auto& in = scan_u();
    auto& w = insert_t(x, y);
    in.output() >> w.input();
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, insert_from_other_table_keep_forward) {
    // scan(U) - limit - insert(T)
    auto& in = scan_u();
    auto& l = limit();
    auto& w = insert_t(x, y);
    in.output() >> l.input();
    l.output() >> w.input();
    expect_existing_forward(false);
}

TEST_F(collect_exchange_steps_write_test, delete_scan) {
    // scan(T) - delete(T)
    auto& in = scan_t();
    auto& w = delete_t();
    in.output() >> w.input();
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, update_scan) {
    // scan(T) - project - update(T.V)
    auto& in = scan_t();
    auto& e = r.insert(relation::project {
            relation::project::column { constant(1), x },
    });
    auto& w = update_t(x, tv);
    in.output() >> e.input();
    e.output() >> w.input();
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, update_primary_key) {
    // scan(T) - update(T.K)
    auto& in = scan_t();
    auto& w = update_t(v, tk);
    in.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, insert_scan) {
    // scan(T) - insert(T)
    auto& in = scan_t();
    auto& w = insert_t(v, g);
    in.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, delete_join_find) {
    // scan(T) - join_find(T) - delete(T)
    auto& in = scan_t();
    auto& j = join_find_t(v, relation::join_kind::semi);
    auto& w = delete_t();
    in.output() >> j.left();
    j.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, update_join_scan) {
    // scan(T) - join_scan(T) - update(T.V)
    auto& in = scan_t();
    auto& j = r.insert(relation::join_scan {
            relation::join_kind::semi,
            bindings(*t_secondary),
            {},
            {
                    {
                            relation::join_scan::key { tg, varref { v } },
                    },
                    relation::endpoint_kind::prefixed_inclusive,
            },
            {
                    {
                            relation::join_scan::key { tg, varref { v } },
                    },
                    relation::endpoint_kind::prefixed_inclusive,
            },
    });
    auto& w = update_t(g, tv);
    in.output() >> j.left();
    j.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, insert_join_find) {
    // scan(U) - join_find(T) - insert(T)
    auto& in = scan_u();
    auto& j = join_find_t(y, relation::join_kind::left_outer);
    auto& w = insert_t(x, y);
    in.output() >> j.left();
    j.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, delete_join_find_other_table) {
    // scan(T) - join_find(U) - delete(T)
    auto& in = scan_t();
    auto& j = r.insert(relation::join_find {
            relation::join_kind::semi,
            bindings(*u_primary),
            {},
            {
                    relation::join_find::key { uk, varref { v } },
            },
    });
    auto& w = delete_t();
    in.output() >> j.left();
    j.output() >> w.input();
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, separated_by_distinct) {
    // scan(T) - distinct - insert(T)
    auto& in = scan_t();
    auto& d = r.insert(relation::intermediate::distinct {
            { v, g },
    });
    auto& w = insert_t(v, g);
    in.output() >> d.input();
    d.output() >> w.input();
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, separated_by_aggregate_group) {
    // scan(T) - aggregate{group} - insert(T)
    auto& in = scan_t();
    auto& a = r.insert(relation::intermediate::aggregate {
            { v, g },
            {},
    });
    auto& w = insert_t(v, g);
    in.output() >> a.input();
    a.output() >> w.input();
    options.add(a, aggregate_info { aggregate_info::strategy_type::group });
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, separated_by_aggregate_exchange) {
    // scan(T) - aggregate{exchange} - insert(T)
    auto& in = scan_t();
    auto& a = r.insert(relation::intermediate::aggregate {
            { v, g },
            {},
    });
    auto& w = insert_t(v, g);
    in.output() >> a.input();
    a.output() >> w.input();
    options.add(a, aggregate_info { aggregate_info::strategy_type::exchange });
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, separated_by_cogroup_join) {
    /*
     * scan(U) -\
     *           join - insert(T)
     * scan(T) -/
     */
    auto& left = scan_u();
    auto& right = scan_t();
    auto& j = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
    });
    auto endpoint = [&] {
        return relation::intermediate::join::endpoint {
                {
                        relation::intermediate::join::key { k, varref { x } },
                },
                relation::endpoint_kind::prefixed_inclusive,
        };
    };
    j.lower() = endpoint();
    j.upper() = endpoint();
    auto& w = insert_t(y, v);
    left.output() >> j.left();
    right.output() >> j.right();
    j.output() >> w.input();
    options.add(j, join_info { join_info::strategy_type::cogroup });
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, broadcast_join_right) {
    /*
     * scan(U) -\
     *           join{broadcast} - insert(T)
     * scan(T) -/
     */
    auto& left = scan_u();
    auto& right = scan_t();
    auto& j = r.insert(relation::intermediate::join {
            relation::join_kind::inner,
            compare(x, k, scalar::comparison_operator::less),
    });
    auto& w = insert_t(y, v);
    left.output() >> j.left();
    right.output() >> j.right();
    j.output() >> w.input();
    options.runtime_features().insert(runtime_feature::broadcast_exchange);
    options.add(j, join_info { join_info::strategy_type::broadcast });
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, broadcast_join_left_delete) {
    /*
     * scan(T) -\
     *           join{broadcast} - delete(T)
     * scan(U) -/
     */
    auto& left = scan_t();
    auto& right = scan_u();
    auto& j = r.insert(relation::intermediate::join {
            relation::join_kind::semi,
            compare(k, x, scalar::comparison_operator::less),
    });
    auto& w = delete_t();
    left.output() >> j.left();
    right.output() >> j.right();
    j.output() >> w.input();
    options.runtime_features().insert(runtime_feature::broadcast_exchange);
    options.add(j, join_info { join_info::strategy_type::broadcast });
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, broadcast_join_left_insert) {
    /*
     * scan(T) -\
     *           join{broadcast} - insert(T)
     * scan(U) -/
     */
    auto& left = scan_t();
    auto& right = scan_u();
    auto& j = r.insert(relation::intermediate::join {
            relation::join_kind::semi,
            compare(k, x, scalar::comparison_operator::less),
    });
    auto& w = insert_t(v, g);
    left.output() >> j.left();
    right.output() >> j.right();
    j.output() >> w.input();
    options.runtime_features().insert(runtime_feature::broadcast_exchange);
    options.add(j, join_info { join_info::strategy_type::broadcast });
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, broadcast_join_both) {
    /*
     * scan(T) -\
     *           join{broadcast} - delete(T)
     * scan(T) -/
     */
    auto& left = scan_t();
    auto& right = r.insert(relation::scan {
            bindings(*t_primary),
            {
                    { tk, x },
            },
    });
    auto& j = r.insert(relation::intermediate::join {
            relation::join_kind::semi,
            compare(k, x, scalar::comparison_operator::less),
    });
    auto& w = delete_t();
    left.output() >> j.left();
    right.output() >> j.right();
    j.output() >> w.input();
    options.runtime_features().insert(runtime_feature::broadcast_exchange);
    options.add(j, join_info { join_info::strategy_type::broadcast });
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, separated_by_sorted_limit) {
    // scan(T) - limit{sort} - insert(T)
    auto& in = scan_t();
    auto& l = limit({ { v, relation::sort_direction::ascendant } });
    auto& w = insert_t(v, g);
    in.output() >> l.input();
    l.output() >> w.input();
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, replace_limit) {
    // scan(T) - limit - insert(T)
    auto& in = scan_t();
    auto& l = limit();
    auto& w = insert_t(v, g);
    in.output() >> l.input();
    l.output() >> w.input();
    expect_existing_forward(true);
    ASSERT_EQ(forwards().size(), 1);
    EXPECT_EQ(forwards().front()->row_slice(), (plan::forward::row_slice_type { {}, 10 }));
}

TEST_F(collect_exchange_steps_write_test, replace_ordered_limit) {
    // scan(T){ordered} - limit{sort} - insert(T)
    auto& in = scan_t();
    in.direction() = relation::scan_direction::forward;
    auto& l = limit({ { k, relation::sort_direction::ascendant } });
    auto& w = insert_t(v, g);
    in.output() >> l.input();
    l.output() >> w.input();
    options.runtime_features().insert(runtime_feature::ordered_forward);
    expect_existing_forward(true);
    ASSERT_EQ(forwards().size(), 1);
    EXPECT_EQ(forwards().front()->row_slice(), (plan::forward::row_slice_type { {}, 10 }));
    EXPECT_EQ(forwards().front()->ordering(), (plan::forward::ordering_type {
            plan::forward_ordering::respect_input,
    }));
}

TEST_F(collect_exchange_steps_write_test, redundant_limit) {
    // scan(T){limit} - limit{redundant} - insert(T)
    auto& in = scan_t();
    in.row_slice() = relation::scan::row_slice_type { {}, 10 };
    auto& l = limit();
    auto& w = insert_t(v, g);
    in.output() >> l.input();
    l.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, replace_union_all) {
    /*
     * scan(T) -\
     *           union_all -\
     * scan(U) -/            union_all - insert(T)
     * scan(U) -------------/
     */
    auto& in0 = scan_t();
    auto& in1 = scan_u();
    auto a = bindings.stream_variable("a");
    auto b = bindings.stream_variable("b");
    auto& in2 = r.insert(relation::scan {
            bindings(*u_primary),
            {
                    { uk, a },
                    { uv, b },
            },
    });
    auto c = bindings.stream_variable("c");
    auto d = bindings.stream_variable("d");
    auto e = bindings.stream_variable("e");
    auto f = bindings.stream_variable("f");
    auto& u0 = r.insert(relation::intermediate::union_ {
            {
                    { v, x, c },
                    { g, y, d },
            },
            relation::set_quantifier::all,
    });
    auto& u1 = r.insert(relation::intermediate::union_ {
            {
                    { c, a, e },
                    { d, b, f },
            },
            relation::set_quantifier::all,
    });
    auto& w = insert_t(e, f);
    in0.output() >> u0.left();
    in1.output() >> u0.right();
    u0.output() >> u1.left();
    in2.output() >> u1.right();
    u1.output() >> w.input();
    expect_existing_forward(true);
}

TEST_F(collect_exchange_steps_write_test, replace_fence) {
    // scan(T) - fence - fence{redundant} - delete(T)
    auto& in = scan_t();
    auto& f0 = r.insert(extension::relation::fence { 7, 8 });
    auto& f1 = r.insert(extension::relation::fence { 8, 0 });
    auto& w = delete_t();
    in.output() >> f0.input();
    f0.output() >> f1.input();
    f1.output() >> w.input();
    expect_existing_forward(true);
}

TEST_F(collect_exchange_steps_write_test, read_after_group) {
    // scan(U) - distinct - join_find(T) - delete(T)
    auto& in = scan_u();
    auto& d = r.insert(relation::intermediate::distinct {
            { y },
    });
    auto& j = join_find_t(y, relation::join_kind::inner, true);
    auto& w = delete_t();
    in.output() >> d.input();
    d.output() >> j.left();
    j.output() >> w.input();
    expect_inserted(w);
}

TEST_F(collect_exchange_steps_write_test, read_after_forward) {
    // scan(T) - limit - join_find(T) - delete(T)
    auto& in = scan_t();
    auto& l = limit();
    auto& j = join_find_t(v, relation::join_kind::semi);
    auto& w = delete_t();
    in.output() >> l.input();
    l.output() >> j.left();
    j.output() >> w.input();
    // NOTE: the inserted exchange also waits for the upstream of the limit
    expect_inserted(w, 1);
}

TEST_F(collect_exchange_steps_write_test, disabled) {
    // scan(T) - insert(T)
    auto& in = scan_t();
    auto& w = insert_t(v, g);
    in.output() >> w.input();
    options.enable_write_read_isolation() = false;
    expect_no_forwards();
}

TEST_F(collect_exchange_steps_write_test, disabled_keep_forward) {
    // scan(T) - limit - insert(T)
    auto& in = scan_t();
    auto& l = limit();
    auto& w = insert_t(v, g);
    in.output() >> l.input();
    l.output() >> w.input();
    options.enable_write_read_isolation() = false;
    expect_existing_forward(false);
}

} // namespace yugawara::analyzer::details
