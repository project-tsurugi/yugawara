#pragma once

#include <optional>

#include <cstddef>

namespace yugawara {

/**
 * @brief limits of the query size, to stop compiling too large queries safely.
 * @details If a query exceeds these limits, the compiler reports compiler_code::exceed_query_size_limit
 *      unless otherwise specified.
 *      All limits are enabled by default.
 *      Each limit is inclusive, and it is not limited if the value is empty. Note that `0` does not mean unlimited.
 */
class query_size_limits {
public:
    /// @brief the limit value type.
    using value_type = std::optional<std::size_t>;

    /// @brief the default value of max_element_count().
    static constexpr std::size_t default_max_element_count = 1'000'000;

    /// @brief the default value of max_intermediate_operator_count().
    static constexpr std::size_t default_max_intermediate_operator_count = 30'000;

    /// @brief the default value of max_step_count().
    static constexpr std::size_t default_max_step_count = 2'000;

    /// @brief the default value of max_process_operator_count().
    static constexpr std::size_t default_max_process_operator_count = 2'000;

    /// @brief the default value of max_total_exchange_column_count().
    static constexpr std::size_t default_max_total_exchange_column_count = 1'000'000;

    /// @brief the default value of max_expression_growth().
    static constexpr std::size_t default_max_expression_growth = 1'000'000;

    /**
     * @brief returns the maximum number of elements in the plan.
     * @details The elements are operators, their columns, and scalar expressions.
     *      If the query refers to shared query definitions, they are counted for each reference.
     * @return the limit, or empty if it is not limited
     */
    [[nodiscard]] value_type& max_element_count() noexcept {
        return max_element_count_;
    }

    /// @copydoc max_element_count()
    [[nodiscard]] value_type const& max_element_count() const noexcept {
        return max_element_count_;
    }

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

    /**
     * @brief returns the maximum number of steps in the execution plan, including both processes and exchanges.
     * @return the limit, or empty if it is not limited
     */
    [[nodiscard]] value_type& max_step_count() noexcept {
        return max_step_count_;
    }

    /// @copydoc max_step_count()
    [[nodiscard]] value_type const& max_step_count() const noexcept {
        return max_step_count_;
    }

    /**
     * @brief returns the maximum number of operators in each process of the execution plan.
     * @details This may also count operators which are finally removed from the process.
     *      The runtime may consume the stack in proportion to the number of operators in a process.
     * @return the limit, or empty if it is not limited
     */
    [[nodiscard]] value_type& max_process_operator_count() noexcept {
        return max_process_operator_count_;
    }

    /// @copydoc max_process_operator_count()
    [[nodiscard]] value_type const& max_process_operator_count() const noexcept {
        return max_process_operator_count_;
    }

    /**
     * @brief returns the maximum total number of columns of all exchanges in the execution plan.
     * @details This may also count columns which are finally removed from the exchanges.
     * @return the limit, or empty if it is not limited
     */
    [[nodiscard]] value_type& max_total_exchange_column_count() noexcept {
        return max_total_exchange_column_count_;
    }

    /// @copydoc max_total_exchange_column_count()
    [[nodiscard]] value_type const& max_total_exchange_column_count() const noexcept {
        return max_total_exchange_column_count_;
    }

    /**
     * @brief returns the maximum number of scalar expressions which each operation of the compiler can add.
     * @details Some operations copy scalar expressions, and the copies may grow much larger than the statement.
     *      This limits the total number of the expressions added by the copies in a statement,
     *      for each kind of operation individually.
     *      If an operation exceeds this limit, the compiler:
     *      - reports compiler_code::exceed_query_size_limit, if the operation is mandatory to compile the statement
     *      - suppresses the rest of the operation, if it is only to improve the performance
     * @return the limit, or empty if it is not limited
     */
    [[nodiscard]] value_type& max_expression_growth() noexcept {
        return max_expression_growth_;
    }

    /// @copydoc max_expression_growth()
    [[nodiscard]] value_type const& max_expression_growth() const noexcept {
        return max_expression_growth_;
    }

private:
    value_type max_element_count_ { default_max_element_count };
    value_type max_intermediate_operator_count_ { default_max_intermediate_operator_count };
    value_type max_step_count_ { default_max_step_count };
    value_type max_process_operator_count_ { default_max_process_operator_count };
    value_type max_total_exchange_column_count_ { default_max_total_exchange_column_count };
    value_type max_expression_growth_ { default_max_expression_growth };
};

} // namespace yugawara
