#include <yugawara/binding/aggregate_function_utils.h>

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <takatori/type/character.h>
#include <takatori/type/decimal.h>
#include <takatori/type/primitive.h>

#include <yugawara/binding/aggregate_function_info.h>
#include <yugawara/binding/factory.h>

namespace yugawara::binding {

namespace t = ::takatori::type;

using well_known_kind = aggregate_function_info::well_known_kind;
using kind = aggregate_function_default_kind;
using type_pointer = std::shared_ptr<t::data const>;

class aggregate_function_utils_test : public ::testing::Test {
protected:
    factory bindings {};

    type_pointer int4 = std::make_shared<t::int4>();
    type_pointer int8 = std::make_shared<t::int8>();

    ::takatori::descriptor::aggregate_function function(
            std::string_view name,
            std::optional<well_known_kind> well_known,
            type_pointer return_type,
            std::vector<type_pointer> parameter_types) {
        auto decl = std::make_shared<aggregate::declaration>(
                aggregate::declaration::minimum_builtin_function_id + 1,
                std::string { name },
                std::move(return_type),
                std::move(parameter_types),
                true);
        return bindings(std::make_shared<aggregate_function_info>(std::move(decl), well_known));
    }
};

TEST_F(aggregate_function_utils_test, count_rows) {
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count_rows, int8, {})), kind::zero);
}

TEST_F(aggregate_function_utils_test, count) {
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count, int8, { int4 })), kind::zero);
}

TEST_F(aggregate_function_utils_test, count_distinct) {
    EXPECT_EQ(default_kind_of(function("count$distinct", well_known_kind::count_distinct, int8, { int4 })), kind::zero);
}

TEST_F(aggregate_function_utils_test, count_return_types) {
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count, int4, { int4 })), kind::zero);
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count, std::make_shared<t::decimal>(), { int4 })), kind::zero);
}

TEST_F(aggregate_function_utils_test, count_not_well_known) {
    // the function is named "count", but the SQL front-end did not mark it as well-known
    EXPECT_EQ(default_kind_of(function("count", {}, int8, { int4 })), kind::null);
}

TEST_F(aggregate_function_utils_test, count_inconsistent_parameters) {
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count_rows, int8, { int4 })), kind::unknown);
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count, int8, {})), kind::unknown);
    EXPECT_EQ(default_kind_of(function("count$distinct", well_known_kind::count_distinct, int8, {})), kind::unknown);
}

TEST_F(aggregate_function_utils_test, count_inconsistent_return_type) {
    auto varchar = std::make_shared<t::character>(t::varying);
    EXPECT_EQ(default_kind_of(function("count", well_known_kind::count, varchar, { int4 })), kind::unknown);
}

TEST_F(aggregate_function_utils_test, max) {
    EXPECT_EQ(default_kind_of(function("max", well_known_kind::max, int4, { int4 })), kind::null);
}

} // namespace yugawara::binding
