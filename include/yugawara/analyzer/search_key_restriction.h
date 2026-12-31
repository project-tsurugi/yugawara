#pragma once

#include <functional>

#include <takatori/type/data.h>

namespace yugawara::analyzer {

/**
 * @brief decides whether values must not be used to search for index entries, from their types.
 * @details Searching for index entries requires converting the search key values into the type of the index key column.
 *      If the conversion is not available, the compiler must not use such values as the search keys of
 *      `find`, `scan`, `join_find`, and `join_scan`.
 *      Conditions with such values are evaluated for individual rows instead.
 *
 *      The first argument is the type of the index key column, and the second is the type of the search key value.
 *      This returns `true` if the value must not be used as the search key for the column, or `false` otherwise.
 *
 *      If this is empty, there are no restrictions.
 * @note This is not called if the compiler cannot determine the types, and then the values are not restricted.
 */
using search_key_restriction = std::function<bool(
        ::takatori::type::data const& key_type,
        ::takatori::type::data const& value_type)>;

} // namespace yugawara::analyzer
