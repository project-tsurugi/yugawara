#pragma once

#include <memory>
#include <vector>

#include <takatori/relation/intermediate/extension.h>
#include <takatori/relation/details/mapping_element.h>

#include <takatori/util/clone_tag.h>
#include <takatori/util/optional_ptr.h>

#include "extension_id.h"

namespace yugawara::extension::relation {

/**
 * @brief pseudo relation expression that represents a subquery.
 */
class subquery final : public ::takatori::relation::intermediate::extension {
public:
    /// @brief the extension ID of this type.
    static constexpr extension_id_type extension_tag = subquery_id;

    /// @brief variable mapping type.
    using mapping_type = ::takatori::relation::details::mapping_element;

    /**
     * @brief creates a new object.
     * @param query_graph the query graph which represents this subquery operation
     * @param mappings the variable mappings
     *      each source represents the subquery output column,
     *      and destination represents the outer query column
     * @param is_clone whether this subquery is a clone of another subquery
     */
    explicit subquery(graph_type query_graph, std::vector<mapping_type> mappings, bool is_clone = false);

    /**
     * @brief creates a new object which shares the query graph with other subqueries.
     * @param query_graph the query graph which represents this subquery operation, must not be null
     * @param mappings the variable mappings
     *      each source represents the subquery output column,
     *      and destination represents the outer query column
     */
    explicit subquery(std::shared_ptr<graph_type const> query_graph, std::vector<mapping_type> mappings) noexcept;

    /**
     * @brief creates a new object.
     * @details The new object shares the query graph with the copy source.
     * @param other the copy source
     */
    explicit subquery(::takatori::util::clone_tag_t, subquery const& other);

    /**
     * @brief creates a new object.
     * @param other the move source
     */
    explicit subquery(::takatori::util::clone_tag_t, subquery&& other) noexcept;

    [[nodiscard]] ::takatori::util::sequence_view<input_port_type> input_ports() noexcept override;
    [[nodiscard]] ::takatori::util::sequence_view<input_port_type const> input_ports() const noexcept override;
    [[nodiscard]] ::takatori::util::sequence_view<output_port_type> output_ports() noexcept override;
    [[nodiscard]] ::takatori::util::sequence_view<output_port_type const> output_ports() const noexcept override;
    [[nodiscard]] subquery* clone() const& override;
    [[nodiscard]] subquery* clone() && override;
    [[nodiscard]] extension_id_type extension_id() const noexcept override;

    /**
     * @brief returns the output port of this expression.
     * @return the output port
     */
    [[nodiscard]] output_port_type& output() noexcept;

    /// @copydoc output()
    [[nodiscard]] output_port_type const& output() const noexcept;

    /**
     * @brief returns the query graph which represents this subquery operation.
     * @details The graph may be shared with other subqueries, in which case they have the same variable declarations.
     *      To modify it, make a copy of the graph and declare its variables again.
     * @return the query graph
     */
    [[nodiscard]] graph_type const& query_graph() const noexcept;

    /**
     * @brief returns the query graph to share it with other subqueries.
     * @return the query graph
     */
    [[nodiscard]] std::shared_ptr<graph_type const> const& shared_query_graph() const noexcept;

    /**
     * @brief returns the variable mappings.
     *      each source represents the subquery output column,
     *      and destination represents the outer query column
     * @return the variable mappings
     */
    [[nodiscard]] std::vector<mapping_type>& mappings() noexcept;

    /// @copydoc mappings()
    [[nodiscard]] std::vector<mapping_type> const& mappings() const noexcept;

    /**
     * @brief returns the output port of subquery if defined.
     * @return the subquery output port
     * @return empty if it is not defined or ambiguous
     */
    [[nodiscard]] ::takatori::util::optional_ptr<output_port_type const> find_output_port() const noexcept;

    /**
     * @brief returns whether this subquery is a clone of another subquery.
     * @details This is used to distinguish original subqueries and cloned subqueries for optimization purposes.
     *      This does not affect the semantics of the query, and it is not considered in equality comparison.
     *      If it is true, another subquery may have the same variable declarations.
     *      The compiler no longer refers to this value.
     *      Even if it is false, the query graph may be shared with other subqueries.
     * @return true if this is a clone
     * @return false otherwise
     */
    [[nodiscard]] bool& is_clone() noexcept;

    /// @copydoc is_clone()
    [[nodiscard]] bool is_clone() const noexcept;

    /**
     * @brief returns whether the two elements are equivalent.
     * @details This operation does not consider which the input/output ports are connected to.
     * @param a the first element
     * @param b the second element
     * @return true if a == b
     * @return false otherwise
     */
    friend bool operator==(subquery const& a, subquery const& b) noexcept;

    /**
     * @brief returns whether the two elements are different.
     * @details This operation does not consider which the input/output ports are connected to.
     * @param a the first element
     * @param b the second element
     * @return true if a != b
     * @return false otherwise
     */
    friend bool operator!=(subquery const& a, subquery const& b) noexcept;

    /**
     * @brief appends string representation of the given value.
     * @param out the target output
     * @param value the target value
     * @return the output
     */
    friend std::ostream& operator<<(std::ostream& out, subquery const& value);

protected:
    [[nodiscard]] bool equals(extension const& other) const noexcept override;
    std::ostream& print_to(std::ostream& out) const override;

private:
    output_port_type output_;
    std::shared_ptr<graph_type const> query_graph_;
    std::vector<mapping_type> mappings_;
    bool is_clone_ { false };
};

} // namespace yugawara::extension::relation
