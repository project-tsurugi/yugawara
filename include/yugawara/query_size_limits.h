#pragma once

#include <optional>

#include <cstddef>

namespace yugawara {

/**
 * @brief limits of the query size, to stop compiling too large queries safely.
 * @details If a query exceeds these limits, the compiler reports compiler_code::exceed_query_size_limit.
 *      All limits are enabled by default.
 *      Each limit is inclusive, and it is not limited if the value is empty. Note that `0` does not mean unlimited.
 */
class query_size_limits {
public:
    /// @brief the limit value type.
    using value_type = std::optional<std::size_t>;

    /// @brief the default value of max_intermediate_operator_count().
    static constexpr std::size_t default_max_intermediate_operator_count = 30'000;

    /**
     * @brief returns the maximum number of operators in the plan before the optimization.
     * @details If the query refers to shared query definitions, they are counted for each reference.
     * @return the limit, or empty if it is not limited
     */
    [[nodiscard]] value_type& max_intermediate_operator_count() noexcept {
        return max_intermediate_operator_count_;
    }

    /// @copydoc max_intermediate_operator_count()
    [[nodiscard]] value_type const& max_intermediate_operator_count() const noexcept {
        return max_intermediate_operator_count_;
    }

private:
    value_type max_intermediate_operator_count_ { default_max_intermediate_operator_count };
};

} // namespace yugawara
