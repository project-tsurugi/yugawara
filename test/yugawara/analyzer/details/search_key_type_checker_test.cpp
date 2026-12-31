#include <yugawara/analyzer/details/search_key_type_checker.h>

#include <gtest/gtest.h>

#include <takatori/relation/emit.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/project.h>
#include <takatori/relation/scan.h>

#include <takatori/scalar/binary.h>
#include <takatori/scalar/cast.h>

#include <takatori/type/decimal.h>
#include <takatori/type/primitive.h>

#include <yugawara/binding/factory.h>
#include <yugawara/storage/configurable_provider.h>
#include <yugawara/variable/declaration.h>

#include <yugawara/testing/utils.h>

namespace yugawara::analyzer::details {

// import test utils
using namespace ::yugawara::testing;

using kind = ::takatori::type::type_kind;

class search_key_type_checker_test: public ::testing::Test {
protected:
    binding::factory bindings {};

    storage::configurable_provider storages;

    std::shared_ptr<storage::table> t0 = storages.add_table({
            "T0",
            {
                    { "I", t::int4() },
                    { "D", t::decimal(5, 2) },
                    { "F", t::float8() },
            },
    });
    std::shared_ptr<storage::index> i0 = storages.add_index({ t0, "I0", });

    descriptor::variable ci = bindings.stream_variable("ci");
    descriptor::variable cd = bindings.stream_variable("cd");
    descriptor::variable cf = bindings.stream_variable("cf");

    relation::scan scan() {
        return relation::scan {
                bindings(*i0),
                {
                        { bindings(t0->columns()[0]), ci },
                        { bindings(t0->columns()[1]), cd },
                        { bindings(t0->columns()[2]), cf },
                },
        };
    }

    // the numbers are only available for the same category, and integers are also available for floats
    search_key_restriction restriction = [](auto&& key, auto&& value) {
        switch (key.kind()) {
            case kind::int4: return value.kind() == kind::decimal || value.kind() == kind::float8;
            case kind::decimal: return value.kind() == kind::int4 || value.kind() == kind::float8;
            case kind::float8: return value.kind() == kind::decimal;
            default: return false;
        }
    };

    static scalar::cast cast_as(::takatori::type::data&& type) {
        return scalar::cast { std::move(type), scalar::cast_loss_policy::ignore, constant(1) };
    }
};

TEST_F(search_key_type_checker_test, expression) {
    relation::graph_type r;
    auto&& in = r.insert(scan());
    auto&& out = r.insert(relation::emit { ci });
    in.output() >> out.input();

    search_key_type_checker checker { restriction };
    checker.resolve(r);
    EXPECT_TRUE(checker(ci, constant(1)));
    EXPECT_TRUE(checker(ci, cast_as(t::int8())));
    EXPECT_FALSE(checker(ci, cast_as(t::decimal(5, 2))));
    EXPECT_FALSE(checker(ci, cast_as(t::float8())));
    EXPECT_FALSE(checker(cd, constant(1)));
    EXPECT_TRUE(checker(cd, cast_as(t::decimal(5, 2))));
    EXPECT_TRUE(checker(cf, constant(1)));
    EXPECT_FALSE(checker(cf, cast_as(t::decimal(5, 2))));

    // computed from the operands
    using op = scalar::binary_operator;
    EXPECT_TRUE(checker(ci, scalar::binary { op::add, constant(1), constant(2) }));
    EXPECT_FALSE(checker(ci, scalar::binary { op::add, constant(1), cast_as(t::float8()) }));

    // NULL
    EXPECT_TRUE(checker(ci, unknown()));
    EXPECT_TRUE(checker(cd, unknown()));
}

TEST_F(search_key_type_checker_test, variable) {
    auto x0 = bindings.stream_variable("x0");
    auto x1 = bindings.stream_variable("x1");
    relation::graph_type r;
    auto&& in = r.insert(scan());
    auto&& project = r.insert(relation::project {
            relation::project::column { varref(ci), x0 },
            relation::project::column { scalar::binary { scalar::binary_operator::add, varref(ci), varref(cf) }, x1 },
    });
    auto&& out = r.insert(relation::emit { x0, x1 });
    in.output() >> project.input();
    project.output() >> out.input();

    auto int8_variable = bindings.external_variable(variable::declaration { "p0", t::int8() });
    auto decimal_variable = bindings.external_variable(variable::declaration { "p1", t::decimal(5, 2) });

    search_key_type_checker checker { restriction };
    checker.resolve(r);
    EXPECT_FALSE(checker(ci, varref(cd)));
    EXPECT_FALSE(checker(cd, varref(ci)));
    EXPECT_TRUE(checker(cf, varref(ci)));
    EXPECT_TRUE(checker(ci, varref(x0)));
    EXPECT_FALSE(checker(ci, varref(x1)));
    EXPECT_TRUE(checker(ci, varref(int8_variable)));
    EXPECT_FALSE(checker(ci, varref(decimal_variable)));
}

TEST_F(search_key_type_checker_test, graph_changed) {
    // the types are still available after the expressions were disposed
    auto x0 = bindings.stream_variable("x0");
    relation::graph_type r;
    auto&& in = r.insert(scan());
    auto&& project = r.insert(relation::project {
            relation::project::column { scalar::binary { scalar::binary_operator::add, varref(ci), varref(cf) }, x0 },
    });
    auto&& out = r.insert(relation::emit { x0 });
    in.output() >> project.input();
    project.output() >> out.input();

    search_key_type_checker checker { restriction };
    checker.resolve(r);
    r.clear();

    EXPECT_FALSE(checker(ci, varref(x0)));
    EXPECT_TRUE(checker(cf, varref(x0)));
}

TEST_F(search_key_type_checker_test, scan) {
    auto in = scan();
    search_key_type_checker checker { restriction };
    checker.resolve(in);
    EXPECT_TRUE(checker(ci, constant(1)));
    EXPECT_FALSE(checker(cd, constant(1)));
}

TEST_F(search_key_type_checker_test, unresolved) {
    // regarded as available if the types are unknown, even if the all types are restricted
    auto unresolved = bindings.stream_variable("unresolved");
    auto in = scan();
    search_key_restriction all = [](auto&&, auto&&) { return true; };
    search_key_type_checker checker { all };
    checker.resolve(in);
    EXPECT_TRUE(checker(unresolved, constant(1)));
    EXPECT_TRUE(checker(ci, varref(unresolved)));
    EXPECT_FALSE(checker(ci, constant(1)));
}

} // namespace yugawara::analyzer::details
