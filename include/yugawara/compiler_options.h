#pragma once

#include <memory>

#include <cstddef>

#include <takatori/util/maybe_shared_ptr.h>

#include <yugawara/analyzer/index_estimator.h>
#include <yugawara/analyzer/index_selection_parameters.h>
#include <yugawara/analyzer/search_key_restriction.h>
#include <yugawara/storage/prototype_processor.h>
#include <yugawara/remote/symbol_location_query.h>
#include <yugawara/remote/location_options.h>

#include "query_size_limits.h"
#include "runtime_feature.h"
#include "restricted_feature.h"

namespace yugawara {

/**
 * @brief options of compiler.
 */
class compiler_options {
public:
    /**
     * @brief the default supported runtime features.
     * @see runtime_features()
     */
    static constexpr runtime_feature_set default_runtime_features { runtime_feature_all };

    /**
     * @brief the default list of restricted features.
     * @see restricted_features()
     */
    static constexpr restricted_feature_set default_restricted_features {};

    /**
     * @brief the default value for enabling disjunction range hinting.
     * @see enable_disjunction_range_hinting()
     */
    static constexpr bool default_enable_disjunction_range_hinting = true;

    /**
     * @brief the default value for enabling external variable inlining.
     * @see enable_external_variable_inlining()
     */
    static constexpr bool default_enable_external_variable_inlining = false;

    /**
     * @brief the default value for enabling filter combining.
     * @see enable_filter_combining()
     */
    static constexpr bool default_enable_filter_combining = false;

    /**
     * @brief the default value for enabling write-read isolation.
     * @see enable_write_read_isolation()
     */
    static constexpr bool default_enable_write_read_isolation = true;

    /**
     * @brief the default value for enabling optimizer hints.
     * @see enable_optimizer_hints()
     */
    static constexpr bool default_enable_optimizer_hints = true;

    /**
     * @brief the default value of the maximum row count of the partial limits.
     * @see max_partial_limit_count()
     */
    static constexpr std::size_t default_max_partial_limit_count = 1000;

    /**
     * @brief creates a new instance with default options.
     * @param storage_processor the storage element prototype processor for accepting storage element definitions
     * @param index_estimator the index estimator for index selection
     * @see runtime_features()
     * @see restricted_features()
     */
    compiler_options( // NOLINT(*-explicit-constructor, *-explicit-conversions)
            ::takatori::util::maybe_shared_ptr<::yugawara::storage::prototype_processor> storage_processor,
            ::takatori::util::maybe_shared_ptr<::yugawara::analyzer::index_estimator const> index_estimator = {}) noexcept;

    /**
     * @brief creates a new instance with default options.
     * @param runtime_features the supported runtime features
     * @param storage_processor the storage element prototype processor for accepting storage element definitions
     * @param index_estimator the index estimator for index selection
     */
    compiler_options( // NOLINT
            runtime_feature_set runtime_features = default_runtime_features,
            ::takatori::util::maybe_shared_ptr<::yugawara::storage::prototype_processor> storage_processor = {},
            ::takatori::util::maybe_shared_ptr<::yugawara::analyzer::index_estimator const> index_estimator = {}) noexcept;

    /**
     * @brief returns the available feature set of the target environment.
     * @return the available features
     * @see restricted_features()
     */
    [[nodiscard]] runtime_feature_set& runtime_features() noexcept;

    /// @copydoc runtime_features()
    [[nodiscard]] runtime_feature_set const& runtime_features() const noexcept;

    /**
     * @brief returns the restricted feature set of the target environment.
     * @return the restricted features
     * @see runtime_feature()
     */
    [[nodiscard]] restricted_feature_set& restricted_features() noexcept;

    /// @copydoc restricted_features()
    [[nodiscard]] restricted_feature_set const& restricted_features() const noexcept;

    /**
     * @brief returns the storage element processor for handling storage element definitions.
     * @return the storage element prototype processor
     * @return empty if it is absent
     */
    [[nodiscard]] ::takatori::util::maybe_shared_ptr<::yugawara::storage::prototype_processor> storage_processor() const noexcept;

    /**
     * @brief sets the storage element processor.
     * @param storage_processor the storage element processor.
     * @return this
     */
    compiler_options& storage_processor( ::takatori::util::maybe_shared_ptr<::yugawara::storage::prototype_processor> storage_processor) noexcept;

    /**
     * @brief returns the index estimator for index selection.
     * @return the index estimator
     * @return empty if it is absent
     */
    [[nodiscard]] ::takatori::util::maybe_shared_ptr<::yugawara::analyzer::index_estimator const> index_estimator() const noexcept;

    /**
     * @brief sets the index estimator for index selection.
     * @param estimator index estimator
     * @return this
     */
    compiler_options& index_estimator(::takatori::util::maybe_shared_ptr<::yugawara::analyzer::index_estimator const> estimator) noexcept;

    /**
     * @brief returns the parameters to choose an index from the estimations of index_estimator().
     * @return the index selection parameters
     */
    [[nodiscard]] analyzer::index_selection_parameters& index_selection_parameters() noexcept;

    /// @copydoc index_selection_parameters()
    [[nodiscard]] analyzer::index_selection_parameters const& index_selection_parameters() const noexcept;

    /**
     * @brief returns the restriction of values to search for index entries, by their types.
     * @details The compiler never uses the restricted values as the search keys of indices, and chooses other
     *      operations instead, like full scans.
     *      If this is empty (default), the compiler uses values of any types, even if they are not convertible to
     *      the type of the index key column, and then the query may fail.
     *      If this is not empty, the compiler additionally computes the types of variables in the optimization.
     * @return the restriction of the search keys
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
     * @brief returns whether to combine the adjacent `filter` operators into one.
     * @details The combined condition is a conjunction of the original conditions, from the upstream to the downstream.
     * @attention Only enable this if the runtime evaluates the conjunction in `filter` from left to right, and stops
     *      at the first term which is not `TRUE` (that is, `FALSE` or `NULL`).
     *      Otherwise, the succeeding terms may raise errors for the rows which the preceding terms must reject.
     * @return true if it is enabled
     * @return false otherwise
     */
    [[nodiscard]] bool& enable_filter_combining() noexcept;

    /// @copydoc enable_filter_combining()
    [[nodiscard]] bool enable_filter_combining() const noexcept;

    /**
     * @brief returns whether to isolate `write` operators from the operators which read the same table.
     * @details If this is enabled, the `write` operators never affect what the same statement reads.
     *      For this purpose, the compiler may insert additional `forward` exchanges into the execution plan,
     *      or make some of the `forward` exchanges blocking (see takatori::plan::forward::blocking()).
     *      Such plans need extra memory to keep the rows to write, and may take longer.
     * @attention If this is disabled, the statements which read the table to write may produce wrong results,
     *      or may never complete, unless the runtime prevents it.
     * @return true if it is enabled
     * @return false otherwise
     */
    [[nodiscard]] bool& enable_write_read_isolation() noexcept;

    /// @copydoc enable_write_read_isolation()
    [[nodiscard]] bool enable_write_read_isolation() const noexcept;

    /**
     * @brief returns whether to respect the optimizer hints in the query.
     * @details The hints never change the result of the query. The compiler may ignore individual hints
     *      even if this is enabled, for example, if the features to achieve them are not in runtime_features().
     * @return true if it is enabled
     * @return false otherwise, and then the compiler ignores all optimizer hints
     */
    [[nodiscard]] bool& enable_optimizer_hints() noexcept;

    /// @copydoc enable_optimizer_hints()
    [[nodiscard]] bool enable_optimizer_hints() const noexcept;

    /**
     * @brief returns the limits of the query size.
     * @return the limits
     */
    [[nodiscard]] ::yugawara::query_size_limits& query_size_limits() noexcept;

    /// @copydoc query_size_limits()
    [[nodiscard]] ::yugawara::query_size_limits const& query_size_limits() const noexcept;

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
     * @brief returns the options about the executable locations of operations.
     * @return the location options
     */
    [[nodiscard]] remote::location_options& location_options() noexcept;

    /// @copydoc location_options()
    [[nodiscard]] remote::location_options const& location_options() const noexcept;

    /**
     * @brief returns a symbol location query to detect where each symbol is defined.
     * @details This is an alias of location_options().symbol_location_query().
     * @return the symbol location query
     * @return empty if the symbol location query is not specified
     * @deprecated use location_options().symbol_location_query() instead
     * @see remote::location_options::symbol_location_query()
     */
    [[nodiscard]] ::takatori::util::maybe_shared_ptr<remote::symbol_location_query const>& symbol_location_query() noexcept;

    /// @copydoc symbol_location_query()
    [[nodiscard]] ::takatori::util::maybe_shared_ptr<remote::symbol_location_query const> const& symbol_location_query() const noexcept;

private:
    runtime_feature_set runtime_features_ { default_runtime_features };
    restricted_feature_set restricted_features_ { default_restricted_features };
    ::takatori::util::maybe_shared_ptr<::yugawara::storage::prototype_processor> storage_processor_ {};
    ::takatori::util::maybe_shared_ptr<analyzer::index_estimator const> index_estimator_ {};
    analyzer::index_selection_parameters index_selection_parameters_ {};
    analyzer::search_key_restriction search_key_restriction_ {};

    bool enable_disjunction_range_hinting_ { default_enable_disjunction_range_hinting };
    bool enable_external_variable_inlining_ { default_enable_external_variable_inlining };
    bool enable_filter_combining_ { default_enable_filter_combining };
    bool enable_write_read_isolation_ { default_enable_write_read_isolation };
    bool enable_optimizer_hints_ { default_enable_optimizer_hints };
    std::size_t max_partial_limit_count_ { default_max_partial_limit_count };
    ::yugawara::query_size_limits query_size_limits_ {};
    remote::location_options location_options_ {};
};

} // namespace yugawara

