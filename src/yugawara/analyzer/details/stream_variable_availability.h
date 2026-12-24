#pragma once

#include <functional>
#include <unordered_map>
#include <vector>

#include <cstddef>

#include <boost/dynamic_bitset.hpp>

#include <tsl/hopscotch_map.h>

#include <takatori/descriptor/variable.h>
#include <takatori/relation/expression.h>
#include <takatori/relation/graph.h>

namespace yugawara::analyzer::details {

/**
 * @brief answers which inputs of the operators the stream variables come from.
 * @details This only considers the variables given as the targets, and computes the set of them for each input port
 *      at once, from upstream to downstream. Then, each test does not trace the upstream operators.
 *
 *      A variable is available on an input port if and only if stream_variable_flow_info::find() finds it.
 *      That is, this does not ensure that the variable is visible at the port.
 *
 *      This only has the results for the operators which have two or more inputs (e.g. `join`, `union`, and
 *      `intersection`), `join_find`, and `join_scan`.
 *      The results stay valid as long as these operators are neither inserted nor removed, and the variables declared
 *      in the upstream of each port are not changed (e.g. while moving, inserting, or removing `filter` or `limit`).
 */
class stream_variable_availability {
public:
    /// @brief the input port type.
    using input_port_type = ::takatori::relation::expression::input_port_type;

    /**
     * @brief creates a new instance.
     * @param graph the target graph
     * @param targets the variables to test.
     *      If it contains the output columns of `union`, their source columns are also available as the targets.
     * @throws std::domain_error if some operators are not connected, or are not supported.
     *      They are not validated if there are no targets
     */
    explicit stream_variable_availability(
            ::takatori::relation::graph_type const& graph,
            std::vector<::takatori::descriptor::variable> const& targets);

    /**
     * @brief returns whether or not the variable comes from the given input port.
     * @param port the input port of the operator which has two or more inputs, `join_find`, or `join_scan`
     * @param variable the target variable
     * @return true if the variable is declared in the upstream of the port
     * @return false otherwise
     * @throws std::invalid_argument if the variable or the port is not a target
     */
    [[nodiscard]] bool contains(
            input_port_type const& port,
            ::takatori::descriptor::variable const& variable) const;

private:
    using variable_set = ::boost::dynamic_bitset<>;

    tsl::hopscotch_map<
            ::takatori::descriptor::variable,
            std::size_t,
            std::hash<::takatori::descriptor::variable>,
            std::equal_to<>> numbers_;
    std::unordered_map<input_port_type const*, variable_set> available_;

    void add_target(::takatori::descriptor::variable const& variable);
    void add_union_sources(::takatori::relation::expression const& expr);
    [[nodiscard]] variable_set collect(input_port_type const& port) const;
};

} // namespace yugawara::analyzer::details
