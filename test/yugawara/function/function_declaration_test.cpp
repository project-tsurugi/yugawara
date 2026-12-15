#include <yugawara/function/declaration.h>

#include <gtest/gtest.h>

#include <takatori/type/primitive.h>
#include <takatori/type/character.h>

namespace yugawara::function {

class function_declaration_test : public ::testing::Test {};

namespace t = ::takatori::type;

TEST_F(function_declaration_test, simple) {
    declaration d {
        1,
        "f",
        t::int4(),
        {
                t::int8(),
        },
    };

    EXPECT_EQ(d.definition_id(), 1);
    EXPECT_EQ(d.name(), "f");
    EXPECT_EQ(d.return_type(), t::int4());
    ASSERT_EQ(d.parameter_types().size(), 1);
    EXPECT_EQ(d.parameter_types()[0], t::int8());
    EXPECT_EQ(d.features(), (function_feature_set { function_feature::scalar_function }));
}

TEST_F(function_declaration_test, deterministic) {
    declaration d {
            1,
            "f",
            t::int4(),
            {},
            { function_feature::scalar_function, function_feature::deterministic },
    };

    EXPECT_TRUE(d.features().contains(function_feature::scalar_function));
    EXPECT_TRUE(d.features().contains(function_feature::deterministic));
}

TEST_F(function_declaration_test, non_deterministic_by_default) {
    declaration d {
            1,
            "f",
            t::int4(),
            {},
    };

    EXPECT_FALSE(d.features().contains(function_feature::deterministic));
}

TEST_F(function_declaration_test, output) {
    declaration d {
            1,
            "f",
            t::int4(),
            {
                    t::int8(),
                    t::character(t::varying),
            },
            { function_feature::scalar_function },
            "testing",
    };

    std::cout << d << std::endl;
}

} // namespace yugawara::function
