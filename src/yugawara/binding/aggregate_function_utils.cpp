#include "aggregate_function_utils.h"

#include <cstddef>
#include <cstdlib>

#include <takatori/type/decimal.h>

#include <takatori/type/primitive.h>
#include <takatori/value/decimal.h>
#include <takatori/value/primitive.h>

#include <yugawara/aggregate/declaration.h>
#include <yugawara/binding/aggregate_function_info.h>

namespace yugawara::binding {

namespace {

/**
 * @brief returns the default kind of the well-known COUNT function.
 * @param declaration the function declaration
 * @param parameters the number of parameters of the function
 * @return aggregate_function_default_kind::zero if the declaration is consistent with COUNT
 * @return aggregate_function_default_kind::unknown otherwise
 */
aggregate_function_default_kind default_kind_of_count(aggregate::declaration const& declaration, std::size_t parameters) {
    if (declaration.parameter_types().size() != parameters) {
        return aggregate_function_default_kind::unknown;
    }
    using type_kind = ::takatori::type::type_kind;
    auto return_type = declaration.return_type().kind();
    if (return_type != type_kind::int4 && return_type != type_kind::int8 && return_type != type_kind::decimal) {
        return aggregate_function_default_kind::unknown;
    }
    return aggregate_function_default_kind::zero;
}

} // namespace

aggregate_function_default_kind default_kind_of(::takatori::descriptor::aggregate_function const& function) {
    auto&& info = unwrap(function);
    auto well_known = info.well_known();
    // NOTE: the functions which are not marked as well-known return NULL as their default, even if they are named "count"
    if (!well_known) {
        return aggregate_function_default_kind::null;
    }
    using well_known_kind = aggregate_function_info::well_known_kind;
    switch (*well_known) {
        case well_known_kind::count_rows:
            return default_kind_of_count(info.declaration(), 0);
        case well_known_kind::count:
        case well_known_kind::count_distinct:
            return default_kind_of_count(info.declaration(), 1);
        case well_known_kind::min:
        case well_known_kind::max:
            return aggregate_function_default_kind::null;
    }
    std::abort();
}

std::unique_ptr<takatori::scalar::immediate> default_value_of(takatori::descriptor::aggregate_function const& function) {
    auto&& decl = unwrap(function).declaration();
    auto kind = default_kind_of(function);
    switch (kind) {
        case aggregate_function_default_kind::null:
            return std::make_unique<takatori::scalar::immediate>(
                    std::make_shared<::takatori::value::unknown>(),
                    decl.shared_return_type());
        case aggregate_function_default_kind::zero:
            switch (decl.return_type().kind()) {
                case ::takatori::type::int4::tag:
                    return std::make_unique<takatori::scalar::immediate>(
                            std::make_shared<::takatori::value::int4>(0),
                            decl.shared_return_type());
                case ::takatori::type::int8::tag:
                    return std::make_unique<takatori::scalar::immediate>(
                            std::make_shared<::takatori::value::int8>(0),
                            decl.shared_return_type());
                case ::takatori::type::decimal::tag:
                    return std::make_unique<takatori::scalar::immediate>(
                            std::make_shared<::takatori::value::decimal>(::takatori::decimal::triple { 0, 0 }),
                            decl.shared_return_type());
            default:
                return {};
            }
        default:
            return {};
    }
}

} // namespace yugawara::binding
