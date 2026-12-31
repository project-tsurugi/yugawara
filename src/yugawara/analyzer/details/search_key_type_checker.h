#pragma once

#include <memory>

#include <takatori/descriptor/variable.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/scan.h>
#include <takatori/scalar/expression.h>

#include <yugawara/analyzer/expression_analyzer.h>
#include <yugawara/analyzer/search_key_restriction.h>
#include <yugawara/analyzer/variable_mapping.h>
#include <yugawara/type/repository.h>

namespace yugawara::analyzer::details {

/**
 * @brief checks whether expressions are available as search keys of indices.
 * @details This only remembers the types of variables, and never refers to the expressions in the graph after
 *      resolve(), so that this is still available after the graph was changed.
 */
class search_key_type_checker {
public:
    /**
     * @brief creates a new instance.
     * @param restriction decides whether values must not be used as the search keys, must not be empty
     */
    explicit search_key_type_checker(search_key_restriction const& restriction);

    /**
     * @brief computes the types of the variables declared in the graph.
     * @param graph the graph which contains the target expressions
     */
    void resolve(::takatori::relation::graph_type const& graph);

    /**
     * @brief computes the types of the variables declared in the scan.
     * @param expression the scan which declares the index keys
     */
    void resolve(::takatori::relation::scan const& expression);

    /**
     * @brief returns whether the expression is available as the search key.
     * @param key the variable of the index key column
     * @param value the expression to compare with the key
     * @return true if the expression is available as the search key
     * @return true if the type of the key or the expression is unknown,
     *      for example, it refers to variables which were not declared at resolve()
     * @return false otherwise
     */
    [[nodiscard]] bool operator()(
            ::takatori::descriptor::variable const& key,
            ::takatori::scalar::expression const& value);

private:
    search_key_restriction const& restriction_;
    type::repository type_repository_ { true };
    std::shared_ptr<variable_mapping> variables_ { std::make_shared<variable_mapping>() };

    void extract_types(expression_analyzer const& analyzer);
};

} // namespace yugawara::analyzer::details
