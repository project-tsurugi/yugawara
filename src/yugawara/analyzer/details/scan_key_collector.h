#pragma once

#include <vector>

#include <tsl/hopscotch_map.h>

#include <takatori/descriptor/variable.h>

#include <takatori/relation/scan.h>

#include <takatori/util/optional_ptr.h>
#include <takatori/util/ownership_reference.h>
#include <takatori/util/sequence_view.h>

#include <yugawara/storage/table.h>

#include "search_key_term_builder.h"

namespace yugawara::analyzer::details {

class search_key_type_checker;

/**
 * @brief collects scan keys.
 */
class scan_key_collector {
public:
    /// @brief the term of individual scan key elements.
    using term = search_key_term;

    /// @brief the column reference type.
    using column_ref = std::reference_wrapper<storage::column const>;

    /**
     * @brief the scope of conditions to collect scan key terms.
     */
    enum class scope {
        /// @brief only the filters which directly succeed the scan.
        scan,
        /// @brief the filters which directly succeed the scan, and the condition of the succeeding join.
        join,
    };

    /**
     * @brief creates a new instance, which accepts values of any types as the scan keys.
     */
    scan_key_collector() = default;

    /**
     * @brief creates a new instance.
     * @param type_checker decides whether the values are available as the scan keys,
     *      or empty to accept values of any types
     */
    explicit scan_key_collector(::takatori::util::optional_ptr<search_key_type_checker> type_checker) noexcept;

    /**
     * @brief collect scan key terms for the target scan expression.
     * @details The target scan operation must not have any endpoint settings.
     *
     *      This also collect from the succeeding `join_relation` operation if `scope::join` is specified.
     *      If there are one or more filters between `scan` and `join_relation`,
     *      merge all filter conditions except scan key into its join condition manually.
     *      This is valid for inner, semi, anti, and left outer joins, because the filters only refer the columns of
     *      the `scan`, and then they never change the result even if they are evaluated in the join condition.
     *      Note that, this is not valid for NAAJ (Null-Aware Anti-Join), whose result depends on whether the input
     *      has nulls, so that this function must not be used for it with such the filters.
     *
     *      Note that, this don't care the `scan` reaches which input port of the succeeding `join_relation`.
     *
     *      If `scope::join` is specified but there is no succeeding `join_relation`, this will return `false`.
     * @param expression the target expression
     * @param target the scope of conditions to collect
     * @return true if any scan key is available
     * @return false otherwise
     */
    [[nodiscard]] bool operator()(::takatori::relation::scan& expression, scope target = scope::scan);

    void clear();

    [[nodiscard]] storage::table const& table() const;

    [[nodiscard]] ::takatori::util::optional_ptr<term> find(storage::column const& column);

    /**
     * @brief returns the range term of the column.
     * @param column the target column
     * @return the range term, even if the column also has equivalent terms
     * @return empty if there are no range terms
     */
    [[nodiscard]] ::takatori::util::optional_ptr<term> find_range(storage::column const& column);

    [[nodiscard]] ::takatori::util::sequence_view<column_ref const> referring() const;

private:
    search_key_term_builder term_builder_;
    ::tsl::hopscotch_map<
            storage::column const*,
            ::takatori::descriptor::variable,
            std::hash<storage::column const*>,
            std::equal_to<>> column_map_;

    ::takatori::util::optional_ptr<storage::table const> table_ {};
    std::vector<column_ref> referring_;
};

} // namespace yugawara::analyzer::details