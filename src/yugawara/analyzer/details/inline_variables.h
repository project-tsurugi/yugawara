#pragma once

#include <memory>
#include <vector>

#include <cstddef>

#include <tsl/hopscotch_map.h>

#include <takatori/descriptor/variable.h>

#include <takatori/scalar/expression.h>

#include <takatori/util/ownership_reference.h>

namespace yugawara::analyzer::details {

class inline_variables {
public:
    /// @brief the value of the variable.
    struct entry_type {
        /// @brief the replacement expression, or empty if it was already moved into the last reference.
        std::unique_ptr<::takatori::scalar::expression> replacement;
        /// @brief the number of references which are not yet replaced.
        std::size_t reference_count;
    };

    using map_type = ::tsl::hopscotch_map<::takatori::descriptor::variable::reference_type, entry_type>;

    /**
     * @brief checks if this has no replacements.
     * @return true if this has no replacements
     * @return false otherwise
     */
    [[nodiscard]] bool empty() const noexcept;

    /**
     * @brief reserves the space for the variables to be inlined.
     * @param size the number of variables to be inlined
     */
    void reserve(std::size_t size);

    /**
     * @brief declares a variable to be inlined.
     * @param variable the target variable
     * @param replacement the replacement expression
     * @param reference_count the number of references to the variable in all the targets to apply.
     *      The last one takes the replacement itself, and the others take its copies.
     *      If it is omitted, every reference takes a copy.
     */
    void declare(
            ::takatori::descriptor::variable variable,
            std::unique_ptr<::takatori::scalar::expression> replacement,
            std::size_t reference_count = static_cast<std::size_t>(-1));

    /**
     * @brief applies the inlining of the variables to the target expression.
     * @param target the target expression
     * @throws std::logic_error if there are more references than the declared count
     */
    void apply(::takatori::util::ownership_reference<::takatori::scalar::expression> target);

private:
    std::vector<::takatori::descriptor::variable> variables_ {};
    map_type replacements_;
};

} // namespace yugawara::analyzer::details
