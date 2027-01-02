#pragma once

#include <optional>

#include <cstddef>

#include <takatori/util/maybe_shared_ptr.h>

#include <yugawara/analyzer/index_estimator.h>
#include <yugawara/analyzer/index_selection_parameters.h>
#include <yugawara/analyzer/search_key_restriction.h>
#include <yugawara/remote/location_options.h>
#include <yugawara/runtime_feature.h>

namespace yugawara::analyzer::details {

/**
 * @brief settings for intermediate execution plan optimizer.
 */
class intermediate_plan_optimizer_options {
public:
    /**
     * @brief creates a new instance with default options.
     */
    intermediate_plan_optimizer_options() = default;

    /**
     * @brief returns the available feature set of the target environment.
     * @return the available features
     */
    [[nodiscard]] runtime_feature_set& runtime_features() noexcept;

    /// @copydoc runtime_features()
    [[nodiscard]] runtime_feature_set const& runtime_features() const noexcept;

    /**
     * @brief returns the index estimator for index selection.
     * @return the index estimator
     */
    [[nodiscard]] analyzer::index_estimator const& index_estimator() const noexcept;

    /**
     * @brief sets the index estimator for index selection.
     * @param estimator index estimator
     * @return this
     */
    intermediate_plan_optimizer_options& index_estimator(
            ::takatori::util::maybe_shared_ptr<analyzer::index_estimator const> estimator) noexcept;

    /**
     * @brief returns the parameters to choose an index from the estimations of index_estimator().
     * @return the index selection parameters
     */
    [[nodiscard]] analyzer::index_selection_parameters& index_selection_parameters() noexcept;

    /// @copydoc index_selection_parameters()
    [[nodiscard]] analyzer::index_selection_parameters const& index_selection_parameters() const noexcept;

    /**
     * @brief returns the restriction of values to search for index entries, by their types.
     * @return the restriction of the search keys
     * @see compiler_options::search_key_restriction()
     */
    [[nodiscard]] analyzer::search_key_restriction& search_key_restriction() noexcept;

    /// @copydoc search_key_restriction()
    [[nodiscard]] analyzer::search_key_restriction const& search_key_restriction() const noexcept;

    /**
     * @brief returns whether to enable disjunction range hinting.
     * @return true if disjunction range hinting is enabled
     * @return false otherwise
     */
    [[nodiscard]] bool& enable_disjunction_range_hinting() noexcept;

    /// @copydoc enable_disjunction_range_hinting()
    [[nodiscard]] bool enable_disjunction_range_hinting() const noexcept;

    /**
     * @brief returns whether to inline external variables.
     * @details if disabled, the optimizer keeps external variable references as-is.
     * @return true if external variable inlining is enabled
     * @return false otherwise
     */
    [[nodiscard]] bool& enable_external_variable_inlining() noexcept;

    /// @copydoc enable_external_variable_inlining()
    [[nodiscard]] bool enable_external_variable_inlining() const noexcept;

    /**
     * @brief returns the maximum row count of the partial `limit` operators.
     * @details The optimizer places a copy of `limit` operator (partial limit) into the left input of left outer joins,
     *      only if its row count is an immediate value, and it is less than or equal to this value.
     *      The original `limit` operator is kept in the downstream of the join.
     *      If this is `0`, the optimizer never places partial limits.
     * @return the maximum row count of the partial limits
     */
    [[nodiscard]] std::size_t& max_partial_limit_count() noexcept;

    /// @copydoc max_partial_limit_count()
    [[nodiscard]] std::size_t max_partial_limit_count() const noexcept;

    /**
     * @brief returns the maximum number of scalar expressions which each operation can add.
     * @details It is not limited by default, and the compiler always sets the value in query_size_limits.
     * @return the limit, or empty if it is not limited
     * @see query_size_limits::max_expression_growth()
     */
    [[nodiscard]] std::optional<std::size_t>& max_expression_growth() noexcept;

    /// @copydoc max_expression_growth()
    [[nodiscard]] std::optional<std::size_t> const& max_expression_growth() const noexcept;

    /**
     * @brief returns whether to combine the adjacent `filter` operators into one.
     * @return true if it is enabled
     * @return false otherwise
     * @see compiler_options::enable_filter_combining()
     */
    [[nodiscard]] bool& enable_filter_combining() noexcept;

    /// @copydoc enable_filter_combining()
    [[nodiscard]] bool enable_filter_combining() const noexcept;

    /**
     * @brief returns whether to respect the optimizer hints in the query.
     * @return true if it is enabled
     * @return false otherwise
     * @see compiler_options::enable_optimizer_hints()
     */
    [[nodiscard]] bool& enable_optimizer_hints() noexcept;

    /// @copydoc enable_optimizer_hints()
    [[nodiscard]] bool enable_optimizer_hints() const noexcept;

    /**
     * @brief returns the options about the execution locations.
     * @details If the symbol location query is present in it, the optimizer moves each term of `filter` conditions
     *      across fences (extension::relation::fence), only if a `filter` operator with the term can be executed
     *      in the upstream location of the fence.
     *      Otherwise, the optimizer never moves any operators across fences.
     * @return the location options
     */
    [[nodiscard]] remote::location_options& location_options() noexcept;

    /// @copydoc location_options()
    [[nodiscard]] remote::location_options const& location_options() const noexcept;

private:
    ::takatori::util::maybe_shared_ptr<analyzer::index_estimator const> index_estimator_ {};
    analyzer::index_selection_parameters index_selection_parameters_ {};
    analyzer::search_key_restriction search_key_restriction_ {};
    runtime_feature_set runtime_features_ { runtime_feature_all };

    bool enable_disjunction_range_hinting_ {};
    bool enable_external_variable_inlining_ {};
    std::size_t max_partial_limit_count_ {};
    std::optional<std::size_t> max_expression_growth_ {};
    bool enable_filter_combining_ {};
    bool enable_optimizer_hints_ {};
    remote::location_options location_options_ {};
};

} // namespace yugawara::analyzer::details
