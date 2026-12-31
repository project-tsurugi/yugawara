#pragma once

#include <unordered_map>

#include <tsl/hopscotch_set.h>
#include <tsl/hopscotch_map.h>

#include <takatori/descriptor/variable.h>
#include <takatori/scalar/expression.h>
#include <takatori/scalar/comparison_operator.h>
#include <takatori/util/optional_ptr.h>
#include <takatori/util/ownership_reference.h>

#include "search_key_term.h"

namespace yugawara::analyzer::details {

class search_key_type_checker;

/**
 * @brief builds search_key_term from predicates.
 */
class search_key_term_builder {
public:
    /**
     * @brief creates a new instance, which accepts values of any types.
     */
    search_key_term_builder() = default;

    /**
     * @brief creates a new instance.
     * @param type_checker decides whether the values are available as the search key,
     *      and then this ignores the predicates with unavailable values. Or empty to accept values of any types.
     */
    explicit search_key_term_builder(::takatori::util::optional_ptr<search_key_type_checker> type_checker) noexcept;

    /**
     * @brief reserve the key variables space.
     * @param count the number of key variables
     */
    void reserve_keys(std::size_t count);

    /**
     * @brief registers the key variable.
     * @param key the key variable
     */
    void add_key(::takatori::descriptor::variable key);

    /**
     * @brief registers a predicate.
     * @note You should register key variables before this operation.
     * @param predicate the predicate expression
     */
    void add_predicate(::takatori::util::ownership_reference<::takatori::scalar::expression> predicate);

    [[nodiscard]] bool empty() const noexcept;

    /**
     * @brief returns the search term for the given key variable.
     * @details If the key has both equivalent and range terms, this returns the equivalent one.
     *      If the key has two or more equivalent terms, this returns one of them (unspecified).
     * @param key the target key variable
     * @return the corresponded search term
     * @return empty if there are no terms for the key
     */
    [[nodiscard]] ::takatori::util::optional_ptr<search_key_term> find(::takatori::descriptor::variable const& key);

    /**
     * @brief returns the range term for the given key variable.
     * @param key the target key variable
     * @return the corresponded range term, even if the key also has equivalent terms
     * @return empty if there are no range terms
     */
    [[nodiscard]] ::takatori::util::optional_ptr<search_key_term> find_range(
            ::takatori::descriptor::variable const& key);

    void clear();

    struct factor_info {
        ::takatori::scalar::comparison_operator operator_kind {};
        ::takatori::util::ownership_reference<::takatori::scalar::expression> term;
        ::takatori::util::ownership_reference<::takatori::scalar::expression> factor;
    };

    using term_map = std::unordered_multimap<
            ::takatori::descriptor::variable,
            search_key_term,
            std::hash<::takatori::descriptor::variable>,
            std::equal_to<>>;

    using variable_set = ::tsl::hopscotch_set<
            ::takatori::descriptor::variable,
            std::hash<::takatori::descriptor::variable>,
            std::equal_to<>>;

    using factor_info_map = std::unordered_multimap<
            ::takatori::descriptor::variable,
            factor_info,
            std::hash<::takatori::descriptor::variable>,
            std::equal_to<>>;

    /**
     * @brief returns the search term for the given key variable.
     * @param key the target key variable
     * @return the corresponded search term
     */
    [[nodiscard]] std::pair<term_map::iterator, term_map::iterator> search(::takatori::descriptor::variable const& key);

private:
    ::takatori::util::optional_ptr<search_key_type_checker> type_checker_ {};
    variable_set keys_;
    factor_info_map factors_;
    term_map terms_;

    void check_before_build();
    void build_terms();
    void build_term(factor_info_map::iterator begin, factor_info_map::iterator end);
};

} // namespace yugawara::analyzer::details
