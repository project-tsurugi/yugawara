#include <yugawara/binding/aggregate_function_info.h>

#include <gtest/gtest.h>

#include <takatori/type/primitive.h>

#include <yugawara/binding/factory.h>

namespace yugawara::binding {

class aggregate_function_info_test : public ::testing::Test {};

namespace t = ::takatori::type;

using well_known_kind = aggregate_function_info::well_known_kind;
using sort_direction = ::takatori::relation::sort_direction;

static std::shared_ptr<aggregate::declaration const> max_declaration() {
    return std::make_shared<aggregate::declaration>(aggregate::declaration {
            aggregate::declaration::minimum_builtin_function_id + 1,
            "max",
            t::int4(),
            {
                    t::int4(),
            },
    });
}

TEST_F(aggregate_function_info_test, well_known) {
    auto decl = max_declaration();
    factory bindings {};
    auto plain = bindings.aggregate_function(decl);
    auto marked = bindings(std::make_shared<aggregate_function_info>(decl, well_known_kind::max));

    EXPECT_FALSE(unwrap(plain).well_known());
    EXPECT_EQ(unwrap(marked).well_known(), well_known_kind::max);
}

TEST_F(aggregate_function_info_test, well_known_is_not_compared) {
    auto decl = max_declaration();
    factory bindings {};
    auto plain = bindings.aggregate_function(decl);
    auto marked = bindings(std::make_shared<aggregate_function_info>(decl, well_known_kind::max));

    EXPECT_EQ(plain, marked);
    EXPECT_EQ(std::hash<::takatori::descriptor::aggregate_function> {}(plain),
            std::hash<::takatori::descriptor::aggregate_function> {}(marked));
}

TEST_F(aggregate_function_info_test, extremum) {
    auto decl = max_declaration();
    aggregate_function_info plain { decl, well_known_kind::max };
    aggregate_function_info hinted { decl, well_known_kind::max, sort_direction::descendant };

    EXPECT_FALSE(plain.early_stop_order());
    EXPECT_EQ(hinted.early_stop_order(), sort_direction::descendant);
    EXPECT_EQ(hinted.well_known(), well_known_kind::max);
}

TEST_F(aggregate_function_info_test, extremum_is_not_compared) {
    auto decl = max_declaration();
    auto plain = wrap(std::make_shared<aggregate_function_info>(decl, well_known_kind::max));
    auto hinted = wrap(std::make_shared<aggregate_function_info>(decl, well_known_kind::max, sort_direction::descendant));

    EXPECT_EQ(plain, hinted);
    EXPECT_EQ(std::hash<::takatori::descriptor::aggregate_function> {}(plain),
            std::hash<::takatori::descriptor::aggregate_function> {}(hinted));
}

} // namespace yugawara::binding
