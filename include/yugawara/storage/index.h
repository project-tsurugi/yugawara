#pragma once

#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "table.h"
#include "index_feature.h"
#include "partition_key_element.h"
#include "details/index_key_element.h"

namespace yugawara::storage {

/**
 * @brief represents an index of a table.
 * @details The entries of an index correspond one-to-one to the rows of its origin table
 *      (that is, to the entries of the primary index):
 *
 *   - each row has exactly one entry in the index
 *   - the position of the entry in the index is determined only by the values of the index key columns
 *     and the primary key columns of the row
 *
 *   Consumers of this index can rely on the above conditions. For example, the SQL compiler assumes that
 *   scanning the index never provides the same row twice, even if the statement updates the row during the scan,
 *   unless it changes the index key columns or the primary key columns.
 * @attention this object does not validate the above conditions: the producer must satisfy them.
 *      To introduce indices which do not satisfy them (e.g. multi-valued indices), they must be distinguishable
 *      by index_feature, and the consumers must be revised.
 */
class index {
public:
    /// @brief the schema definition ID type.
    using definition_id_type = std::size_t;

    /// @brief the simple name type.
    using simple_name_type = std::string;

    /// @brief the key piece type.
    using key = details::index_key_element;

    /// @brief the column reference type.
    using column_ref = std::reference_wrapper<column const>;

    /// @brief the index feature set type.
    using feature_set_type = index_feature_set;

    /// @brief the partition key element type.
    using partition_key = partition_key_element;

    /// @brief the index description type.
    using description_type = std::string;

    /**
     * @brief creates a new object.
     * @param definition_id the table definition ID
     * @param table the origin table
     * @param simple_name the simple name, may be empty string
     * @param keys the index keys
     * @param values the extra columns
     * @param features the index features
     * @param description the optional description of this element
     */
    explicit index(
            std::optional<definition_id_type> definition_id,
            std::shared_ptr<class table const> table,
            simple_name_type simple_name,
            std::vector<key> keys,
            std::vector<column_ref> values,
            feature_set_type features,
            description_type description = {}) noexcept;

    /**
     * @brief creates a new object.
     * @param table the origin table
     * @param simple_name the simple name, may be empty string
     * @param keys the index keys
     * @param values the extra columns
     * @param features the index features
     * @param description the optional description of this element
     */
    explicit index(
            std::shared_ptr<class table const> table,
            simple_name_type simple_name,
            std::vector<key> keys,
            std::vector<column_ref> values,
            feature_set_type features,
            description_type description = {}) noexcept;

    /**
     * @brief creates a new object.
     * @param definition_id the table definition ID
     * @param table the origin table
     * @param simple_name the simple name, may be empty string
     * @param keys the index keys
     * @param values the extra columns
     * @param features the index features
     * @param description the optional description of this element
     */
    index(
            std::optional<definition_id_type> definition_id,
            std::shared_ptr<class table const> table,
            std::string_view simple_name,
            std::initializer_list<key> keys = {},
            std::initializer_list<column_ref> values = {},
            feature_set_type features = { index_feature::find, index_feature::scan },
            description_type description = {});

    /**
     * @brief creates a new object.
     * @param table the origin table
     * @param simple_name the simple name, may be empty string
     * @param keys the index keys
     * @param values the extra columns
     * @param features the index features
     * @param description the optional description of this element
     */
    index(
            std::shared_ptr<class table const> table,
            std::string_view simple_name,
            std::initializer_list<key> keys = {},
            std::initializer_list<column_ref> values = {},
            feature_set_type features = { index_feature::find, index_feature::scan },
            description_type description = {});

    /**
     * @brief returns the index definition ID.
     * @return the definition ID
     * @return empty if it is not specified
     */
    [[nodiscard]] std::optional<definition_id_type> definition_id() const noexcept;

    /**
     * @brief sets the index definition ID.
     * @param definition_id the definition ID
     * @return this
     */
    index& definition_id(std::optional<definition_id_type> definition_id) noexcept;

    /**
     * @brief returns the origin table of this index.
     * @return the origin table
     */
    [[nodiscard]] class table const& table() const noexcept;

    /**
     * @brief returns the origin table of this index for sharing.
     * @return the origin table for sharing
     */
    [[nodiscard]] std::shared_ptr<class table const> const& shared_table() const noexcept;

    /**
     * @brief sets origin table.
     * @attention deprecated: specify the origin table in the constructor instead
     * @param table the origin table
     * @return this
     * @warning Do not change the origin table while this index is registered in a provider.
     *      The provider may keep associating this index with the previous origin table.
     */
    [[deprecated]]
    index& table(std::shared_ptr<class table const> table) noexcept;

    /**
     * @brief returns the simple name of this table.
     * @return the simple name
     * @return empty string if it is not defined
     */
    [[nodiscard]] std::string_view simple_name() const noexcept;

    /**
     * @brief sets the simple name of this table.
     * @param simple_name the simple name
     * @return this
     */
    index& simple_name(simple_name_type simple_name) noexcept;

    /**
     * @brief returns the index key elements.
     * @return the index key elements
     */
    [[nodiscard]] std::vector<key>& keys() noexcept;

    /// @copydoc keys()
    [[nodiscard]] std::vector<key> const& keys() const noexcept;

    /**
     * @brief returns the extra columns.
     * @return the extra columns
     */
    [[nodiscard]] std::vector<column_ref>& values() noexcept;

    /// @copydoc values()
    [[nodiscard]] std::vector<column_ref> const& values() const noexcept;

    /**
     * @brief returns the available features of this index.
     * @return the available features
     */
    [[nodiscard]] feature_set_type& features() noexcept;

    /// @copydoc features()
    [[nodiscard]] feature_set_type const& features() const noexcept;

    /**
     * @brief returns the partition key columns of this index.
     * @details If this index is partitioned, the partition key columns must satisfy the following conditions:
     *
     *   - the number of elements is not greater than the number of keys(), and the i-th element corresponds to
     *     the i-th element of keys(): its partition_key_element::column() is the column of the i-th index key.
     *     That is, the partition key columns are a leading part of the index key columns, and each element
     *     corresponds to a distinct index key (no duplicates)
     *   - only the last element may have a prefix extractor (i.e., may represent a virtual column),
     *     because the elements after one with a prefix extractor cannot form contiguous ranges on the index keys
     *
     *   Consumers of this index can rely on the above conditions.
     *   Currently, only primary indices (tables) can be partitioned.
     * @return the partition key columns
     * @return empty vector if the index is not partitioned
     * @attention this object does not validate the above conditions, the producer must satisfy them
     */
    [[nodiscard]] std::vector<partition_key>& partition_key_columns() noexcept;

    /// @copydoc partition_key_columns()
    [[nodiscard]] std::vector<partition_key> const& partition_key_columns() const noexcept;

    /**
     * @brief returns the optional description of this element.
     * @return the description
     * @return empty string if the description is absent
     */
    [[nodiscard]] description_type const& description() const noexcept;

    /**
     * @brief sets the optional description of this element.
     * @param description the description string, or empty to clear it
     * @return this
     */
    index& description(description_type description) noexcept;

    /**
     * @brief appends string representation of the given value.
     * @param out the target output
     * @param value the target value
     * @return the output
     */
    friend std::ostream& operator<<(std::ostream& out, index const& value);

private:
    std::optional<definition_id_type> definition_id_ {};
    std::shared_ptr<class table const> table_;
    simple_name_type simple_name_;
    std::vector<key> keys_;
    std::vector<column_ref> values_;
    feature_set_type features_;
    std::vector<partition_key> partition_key_columns_ {};
    description_type description_;
};

/**
 * @brief returns whether or not the two indices are same.
 * @param a the first index
 * @param b the second index
 * @return true if the both are same
 * @return false otherwise
 */
constexpr bool operator==(index const& a, index const& b) noexcept {
    return std::addressof(a) == std::addressof(b);
}

/**
 * @brief returns whether or not the two indices are different.
 * @param a the first index
 * @param b the second index
 * @return true if the both are different
 * @return false otherwise
 */
constexpr bool operator!=(index const& a, index const& b) noexcept {
    return !(a == b);
}

} // namespace yugawara::storage
