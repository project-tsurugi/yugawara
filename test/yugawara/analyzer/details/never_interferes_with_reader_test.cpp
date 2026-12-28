#include <yugawara/analyzer/details/never_interferes_with_reader.h>

#include <memory>

#include <gtest/gtest.h>

#include <takatori/type/primitive.h>

#include <takatori/relation/filter.h>
#include <takatori/relation/find.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/project.h>
#include <takatori/relation/scan.h>
#include <takatori/relation/write.h>

#include <yugawara/binding/factory.h>
#include <yugawara/storage/configurable_provider.h>
#include <yugawara/type/repository.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

class never_interferes_with_reader_test : public ::testing::Test {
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

    relation::scan& scan_t(storage::index const& index) {
        return r.insert(relation::scan {
                bindings(index),
                {
                        { tk, k },
                        { tg, g },
                        { tv, v },
                },
        });
    }

    relation::write& write_t(
            write_kind kind,
            descriptor::variable const& key,
            std::vector<relation::write::column> columns = {}) {
        return r.insert(relation::write {
                kind,
                bindings(*t_primary),
                {
                        { key, tk },
                },
                std::move(columns),
        });
    }
};

TEST_F(never_interferes_with_reader_test, delete_scan) {
    auto& in = scan_t(*t_primary);
    auto& w = write_t(write_kind::delete_, k);
    in.output() >> w.input();
    EXPECT_TRUE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, delete_scan_secondary) {
    auto& in = scan_t(*t_secondary);
    auto& w = write_t(write_kind::delete_, k);
    in.output() >> w.input();
    EXPECT_TRUE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, delete_find) {
    auto& in = r.insert(relation::find {
            bindings(*t_secondary),
            {
                    { tk, k },
            },
            {
                    relation::find::key { tg, constant(1) },
            },
    });
    auto& w = write_t(write_kind::delete_, k);
    in.output() >> w.input();
    EXPECT_TRUE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, delete_over_operators) {
    auto z = bindings.stream_variable("z");
    auto& in = scan_t(*t_primary);
    auto& e0 = r.insert(relation::filter {
            compare(g, v),
    });
    auto& e1 = r.insert(relation::project {
            relation::project::column {
                    varref { v },
                    z,
            },
    });
    auto& w = write_t(write_kind::delete_, k);
    in.output() >> e0.input();
    e0.output() >> e1.input();
    e1.output() >> w.input();
    EXPECT_TRUE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, delete_other_key) {
    // the write key is not the primary key of the row
    auto& in = scan_t(*t_primary);
    auto& w = write_t(write_kind::delete_, v);
    in.output() >> w.input();
    EXPECT_FALSE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, delete_computed_key) {
    auto& in = scan_t(*t_primary);
    auto& e = r.insert(relation::project {
            relation::project::column {
                    scalar::binary { scalar::binary_operator::add, varref { k }, constant(1) },
                    x,
            },
    });
    auto& w = write_t(write_kind::delete_, x);
    in.output() >> e.input();
    e.output() >> w.input();
    EXPECT_FALSE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, delete_join_find) {
    auto& in = r.insert(relation::scan {
            bindings(*u_primary),
            {
                    { uk, x },
            },
    });
    auto& j = r.insert(relation::join_find {
            relation::join_kind::inner,
            bindings(*t_primary),
            {
                    { tk, k },
            },
            {
                    relation::join_find::key { tk, varref { x } },
            },
    });
    auto& w = write_t(write_kind::delete_, k);
    in.output() >> j.left();
    j.output() >> w.input();
    EXPECT_FALSE(never_interferes_with_reader(w, j));
    EXPECT_FALSE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, update_value) {
    auto& in = scan_t(*t_primary);
    auto& w = write_t(write_kind::update, k, { { g, tv } });
    in.output() >> w.input();
    EXPECT_TRUE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, update_primary_key) {
    auto& in = scan_t(*t_primary);
    auto& w = write_t(write_kind::update, k, { { g, tk } });
    in.output() >> w.input();
    EXPECT_FALSE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, update_primary_key_scan_secondary) {
    auto& in = scan_t(*t_secondary);
    auto& w = write_t(write_kind::update, k, { { v, tk } });
    in.output() >> w.input();
    EXPECT_FALSE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, update_index_key) {
    auto& in = scan_t(*t_secondary);
    auto& w = write_t(write_kind::update, k, { { v, tg } });
    in.output() >> w.input();
    EXPECT_FALSE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, update_unused_index_key) {
    // the secondary index is not used for reading
    auto& in = scan_t(*t_primary);
    auto& w = write_t(write_kind::update, k, { { v, tg } });
    in.output() >> w.input();
    EXPECT_TRUE(never_interferes_with_reader(w, in));
}

TEST_F(never_interferes_with_reader_test, insert) {
    for (auto kind : { write_kind::insert, write_kind::insert_skip, write_kind::insert_overwrite }) {
        r.clear();
        auto& in = scan_t(*t_primary);
        auto& w = write_t(kind, k, { { k, tk } });
        in.output() >> w.input();
        EXPECT_FALSE(never_interferes_with_reader(w, in)) << kind;
    }
}

TEST_F(never_interferes_with_reader_test, composite_primary_key) {
    // CREATE TABLE C (A INT, B INT, PRIMARY KEY (A, B))
    auto c = storages.add_table({
            "C",
            {
                    { "A", t::int4() },
                    { "B", t::int4() },
            },
    });
    auto primary = storages.add_index({
            c,
            "C",
            { c->columns()[0], c->columns()[1] },
            {},
            { storage::index_feature::primary, storage::index_feature::scan },
    });
    auto ca = bindings(c->columns()[0]);
    auto cb = bindings(c->columns()[1]);
    auto& in = r.insert(relation::scan {
            bindings(*primary),
            {
                    { ca, x },
                    { cb, y },
            },
    });
    auto write = [&](std::vector<relation::write::key> keys) -> relation::write& {
        return r.insert(relation::write { write_kind::delete_, bindings(*primary), std::move(keys), {} });
    };
    {
        auto& w = write({ { x, ca }, { y, cb } });
        in.output() >> w.input();
        EXPECT_TRUE(never_interferes_with_reader(w, in));
        w.input().disconnect_all();
    }
    {
        // swapped
        auto& w = write({ { y, ca }, { x, cb } });
        in.output() >> w.input();
        EXPECT_FALSE(never_interferes_with_reader(w, in));
        w.input().disconnect_all();
    }
    {
        // partial
        auto& w = write({ { x, ca } });
        in.output() >> w.input();
        EXPECT_FALSE(never_interferes_with_reader(w, in));
        w.input().disconnect_all();
    }
}

} // namespace yugawara::analyzer::details
