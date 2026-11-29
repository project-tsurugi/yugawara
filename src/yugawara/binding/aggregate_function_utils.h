#pragma once

#include <memory>

#include <takatori/descriptor/aggregate_function.h>

#include <takatori/scalar/immediate.h>

namespace yugawara::binding {

/**
 * @brief represents default value of aggregate functions.
 */
enum class aggregate_function_default_kind {

    /// @brief default value is not sure.
    unknown,

    /// @brief returns `NULL` if there is no input row.
    null,

    /// @brief returns `0` if there is no input row.
    zero,
};

/**
 * @brief returns the default value kind of the given aggregate function, that is, its result if there is no input row.
 * @details This returns aggregate_function_default_kind::zero only for the well-known COUNT functions
 *      (see aggregate_function_info::well_known_kind), and aggregate_function_default_kind::null for the other
 *      functions, including the ones which are named "count" but not marked as well-known.
 * @param function the target aggregate function
 * @return the default value kind
 * @return aggregate_function_default_kind::unknown if the function is marked as well-known COUNT,
 *      but its declaration is not consistent with it
 */
[[nodiscard]] aggregate_function_default_kind default_kind_of(::takatori::descriptor::aggregate_function const& function);

/**
 * @brief returns the default value of the given aggregate function, that is, its result if there is no input row.
 * @details This computes the value from the default value kind of the function.
 * @param function the target aggregate function
 * @return the default value
 * @return empty if the default value is not sure
 * @see default_kind_of()
 */
[[nodiscard]] std::unique_ptr<::takatori::scalar::immediate> default_value_of(
        ::takatori::descriptor::aggregate_function const& function);

} // namespace yugawara::binding
