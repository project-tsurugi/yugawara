#include "push_down_filters.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <tsl/hopscotch_set.h>

#include <takatori/relation/buffer.h>
#include <takatori/relation/expression_kind.h>
#include <takatori/scalar/binary_operator.h>
#include <takatori/scalar/walk.h>
#include <takatori/relation/intermediate/dispatch.h>

#include <takatori/util/exception.h>
#include <takatori/util/downcast.h>
#include <takatori/util/string_builder.h>

#include <yugawara/analyzer/balanced_binary.h>
#include <yugawara/extension/relation/fence.h>

#include "boolean_constants.h"
#include "decompose_predicate.h"
#include "collect_stream_variables.h"
#include "count_elements.h"
#include "stream_variable_availability.h"

namespace yugawara::analyzer::details {

namespace descriptor = ::takatori::descriptor;
namespace scalar = ::takatori::scalar;
namespace relation = ::takatori::relation;

using ::takatori::util::clone_unique;
using ::takatori::util::enum_tag;
using ::takatori::util::enum_tag_t;
using ::takatori::util::ownership_reference;
using ::takatori::util::string_builder;
using ::takatori::util::throw_exception;
using ::takatori::util::unsafe_downcast;

namespace {

using variable_set = ::tsl::hopscotch_set<
        descriptor::variable,
        std::hash<descriptor::variable>,
        std::equal_to<>>;

template<class Replacement>
class variable_replacer {
public:
    explicit variable_replacer(Replacement& replacement, variable_set const& targets) noexcept :
        replacement_ { replacement },
        targets_ { targets }
    {}

    constexpr void operator()(scalar::expression const&) const noexcept {}

    void operator()(scalar::variable_reference& expr) const {
        if (targets_.contains(expr.variable())) {
            expr.variable() = replacement_(expr.variable());
        }
    }

private:
    Replacement& replacement_;
    variable_set const& targets_;
};

/**
 * @brief a conjunctive term of conditions, which is on the way to its destination.
 */
class term {
public:
    explicit term(std::unique_ptr<scalar::expression> expression) :
        expression_ { std::move(expression) }
    {
        collect_stream_variables(*expression_, [this](descriptor::variable const& v) {
            uses_.emplace(v);
        });
    }

    // NOTE: the copies may declare the same local variables in `let`, but it is safe because their scopes are closed
    // in each copy, and rewrite_stream_variables() renews them individually before the expressions are resolved again
    [[nodiscard]] term clone() const {
        return term { clone_unique(*expression_) };
    }

    /**
     * @brief returns a copy of this term whose stream variables are replaced.
     * @param replacement the function which returns the replacement of the given stream variable
     * @return the rewritten copy
     */
    template<class Replacement>
    [[nodiscard]] term rewrite(Replacement&& replacement) const {
        auto copy = clone_unique(*expression_);
        variable_replacer<Replacement> replacer { replacement, uses_ };
        scalar::walk(replacer, *copy);
        return term { std::move(copy) };
    }

    [[nodiscard]] scalar::expression const& expression() const noexcept {
        return *expression_;
    }

    [[nodiscard]] auto const& uses() const noexcept {
        return uses_;
    }

    [[nodiscard]] bool use(descriptor::variable const& variable) const {
        return uses_.contains(variable);
    }

    /**
     * @brief returns whether or not this term only uses the given variables.
     * @param variables the variables
     * @return true if this term does not use any other variables
     * @return false otherwise
     */
    [[nodiscard]] bool use_only(std::vector<descriptor::variable> const& variables) const {
        return std::all_of(uses_.begin(), uses_.end(), [&](auto&& use) {
            return std::find(variables.begin(), variables.end(), use) != variables.end();
        });
    }

    /**
     * @brief returns the number of scalar expressions in this term.
     * @return the size of this term
     */
    [[nodiscard]] std::size_t size() const {
        return count_elements(*expression_).elements;
    }

    [[nodiscard]] std::unique_ptr<scalar::expression> release() noexcept {
        return std::move(expression_);
    }

private:
    std::unique_ptr<scalar::expression> expression_;
    variable_set uses_;
};

using term_list = std::vector<term>;

/**
 * @brief extracts the terms which satisfy the given predicate.
 * @details The other terms stay in the given list. That is, the terms never move unless they are extracted.
 * @param terms the terms
 * @param predicate the predicate
 * @return the extracted terms
 */
template<class Predicate>
[[nodiscard]] term_list extract(term_list& terms, Predicate&& predicate) {
    term_list extracted {};
    term_list rest {};
    for (auto&& element : terms) {
        (predicate(std::as_const(element)) ? extracted : rest).emplace_back(std::move(element));
    }
    terms = std::move(rest);
    return extracted;
}

void append(term_list& terms, term_list others) {
    terms.insert(terms.end(), std::make_move_iterator(others.begin()), std::make_move_iterator(others.end()));
}

/**
 * @brief takes all conjunctive terms out of the given condition.
 * @details The rest of the condition only consists of the constant `TRUE`.
 * @param condition the condition, may be empty
 * @return the terms in the condition
 */
[[nodiscard]] term_list take_terms(ownership_reference<scalar::expression> condition) {
    term_list results {};
    if (condition) {
        decompose_predicate(std::move(condition), [&](ownership_reference<scalar::expression>&& element) {
            results.emplace_back(element.exchange(make_boolean_expression(true)));
        });
    }
    return results;
}

/**
 * @brief builds a conjunction of the given terms.
 * @param terms the terms
 * @return the conjunction of the terms
 * @return empty if there are no terms
 */
[[nodiscard]] std::unique_ptr<scalar::expression> make_conjunction(term_list terms) {
    std::vector<std::unique_ptr<scalar::expression>> operands {};
    operands.reserve(terms.size());
    for (auto&& element : terms) {
        operands.emplace_back(element.release());
    }
    // NOTE: the number of terms is not limited by the depth of the original condition
    return make_balanced_binary(scalar::binary_operator::conditional_and, std::move(operands));
}

/**
 * @brief collects the stream variables in the conditions which may be moved.
 * @param graph the target graph
 * @return the variables, may include duplicates
 */
[[nodiscard]] std::vector<descriptor::variable> collect_condition_variables(relation::graph_type const& graph) {
    std::vector<descriptor::variable> results {};
    auto collect = [&](scalar::expression const& condition) {
        collect_stream_variables(condition, [&](descriptor::variable const& variable) {
            results.emplace_back(variable);
        });
    };
    for (auto&& expr : graph) {
        if (expr.kind() == relation::filter::tag) {
            collect(unsafe_downcast<relation::filter>(expr).condition());
        } else if (expr.kind() == relation::intermediate::join::tag) {
            if (auto condition = unsafe_downcast<relation::intermediate::join>(expr).condition()) {
                collect(*condition);
            }
        }
    }
    return results;
}

// NOTE: avoid error of Boost polymorphic_allocator, this is equivalent to std::pair
class task_info {
public:
    explicit task_info(relation::expression& expression, term_list terms) :
        expression_ { std::addressof(expression) },
        terms_ { std::move(terms) }
    {}

    [[nodiscard]] relation::expression& expression() noexcept {
        return *expression_;
    }

    [[nodiscard]] term_list& terms() noexcept {
        return terms_;
    }

private:
    relation::expression* expression_;
    term_list terms_;
};

/**
 * @brief moves the terms of conditions to upstream.
 * @details Each operator receives the terms from its downstream (`incoming`), and then decides where to
 *      deploy each of them, by the following operations:
 *
 *      - extract() - takes the terms to move out of the list. The other terms stay in the list.
 *      - forward() - carries the terms to the upstream of the input.
 *      - place_downstream() - places the terms at the output of the operator.
 *      - make_conjunction() - builds the join condition from the terms to place in it.
 */
class engine {
public:
    explicit engine(
            relation::graph_type& graph,
            std::optional<remote::details::element_location> locations,
            std::optional<std::size_t> max_copied_size) :
        graph_ { graph },
        locations_ { std::move(locations) },
        rest_copied_size_ { max_copied_size },
        availability_ { graph, collect_condition_variables(graph) }
    {}

    void process() {
        relation::enumerate_bottom(graph_, [&](relation::expression& expr) {
            schedule(expr, {});
        });
        while (!tasks_.empty()) {
            auto task = std::move(tasks_.back());
            tasks_.pop_back();
            relation::intermediate::dispatch(*this, task.expression(), std::move(task.terms()));
        }
    }

    void operator()(relation::find& expr, term_list incoming) {
        place_downstream(expr.output(), std::move(incoming));
        // no more upstreams
    }

    void operator()(relation::scan& expr, term_list incoming) {
        place_downstream(expr.output(), std::move(incoming));
        // no more upstreams
    }

    void operator()(relation::values& expr, term_list incoming) {
        place_downstream(expr.output(), std::move(incoming));
        // no more upstreams
    }

    void operator()(relation::intermediate::join& expr, term_list incoming) {
        relation::dispatch(*this, expr.operator_kind(), expr, std::move(incoming));
    }

    void operator()(enum_tag_t<relation::join_kind::inner>, relation::intermediate::join& expr, term_list incoming) {
        // NOTE: inner joins can consider the join condition terms as same as incoming terms
        auto own = take_terms(expr.ownership_condition());
        term_list to_left {};
        term_list to_right {};
        extract_for_inputs(incoming, expr, to_left, to_right);
        extract_for_inputs(own, expr, to_left, to_right);

        // the other terms need both inputs
        append(own, std::move(incoming));
        expr.condition(make_conjunction(std::move(own)));

        forward(expr.left(), std::move(to_left));
        forward(expr.right(), std::move(to_right));
    }

    void operator()(
            enum_tag_t<relation::join_kind::left_outer>,
            relation::intermediate::join& expr,
            term_list incoming) {
        /*
         * NOTE: the terms of the join condition which only refer the right columns can be pushed down into
         * the right input, because they only restrict the right rows to be joined, that is,
         * "L LEFT JOIN R ON c AND p(R)" is equivalent to "L LEFT JOIN (R WHERE p(R)) ON c".
         * On the other hand, the other terms of the join condition must be kept, because they decide
         * which left rows are padded with nulls (the left-only terms must not be pushed down into the left input).
         * Also, the incoming terms which refer the right columns must not be pushed down into the join condition,
         * because they remove the rows padded with nulls.
         */
        auto own = take_terms(expr.ownership_condition());
        auto to_left = extract(incoming, available_on(expr.left()));
        auto to_right = extract(own, available_on(expr.right()));

        expr.condition(make_conjunction(std::move(own)));
        place_downstream(expr.output(), std::move(incoming));

        forward(expr.left(), std::move(to_left));
        forward(expr.right(), std::move(to_right));
    }

    void operator()(
            enum_tag_t<relation::join_kind::full_outer>,
            relation::intermediate::join& expr,
            term_list incoming) {
        // NOTE: outer join does not decompose the join condition
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.left(), {});
        forward(expr.right(), {});
    }

    void operator()(
            enum_tag_t<relation::join_kind::left_outer_at_most_one>,
            relation::intermediate::join& expr,
            term_list incoming) {
        // same as left outer join
        operator()(enum_tag<relation::join_kind::left_outer>, expr, std::move(incoming));
    }

    void operator()(enum_tag_t<relation::join_kind::semi>, relation::intermediate::join& expr, term_list incoming) {
        // same as inner join
        operator()(enum_tag<relation::join_kind::inner>, expr, std::move(incoming));
    }

    void operator()(enum_tag_t<relation::join_kind::anti>, relation::intermediate::join& expr, term_list incoming) {
        /*
         * NOTE: same as left outer join:
         * - the right-only terms of the join condition only restrict the right rows to be joined
         * - the other terms of the join condition must be kept, because they decide which left rows are emitted
         * - the incoming terms only refer the left columns, because anti join does not emit the right columns
         * Note that, this is not true for NAAJ (Null-Aware Anti-Join), whose result depends on whether the right
         * input has nulls.
         */
        operator()(enum_tag<relation::join_kind::left_outer>, expr, std::move(incoming));
    }

    void operator()(relation::join_find& expr, term_list incoming) {
        // NOTE: index join is not supported here, it will be generated in the later optimization phase
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.left(), {});
    }

    void operator()(relation::join_scan& expr, term_list incoming) {
        // NOTE: index join is not supported here, it will be generated in the later optimization phase
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.left(), {});
    }

    void operator()(relation::apply& expr, term_list incoming) {
        process_column_definitions(expr, std::move(incoming));
    }

    void operator()(relation::project& expr, term_list incoming) {
        process_column_definitions(expr, std::move(incoming), find_upstream_fence_location(expr.input()));
    }

    void operator()(relation::filter& expr, term_list incoming) {
        auto own = take_terms(expr.ownership_condition());
        // NOTE: the filter must have its condition, even if all terms go away
        expr.condition(make_boolean_expression(true));

        append(incoming, std::move(own));
        forward(expr.input(), std::move(incoming));
    }

    void operator()(relation::identify& expr, term_list incoming) {
        // NOTE: predicates may not use row_id column in most cases..
        auto to_input = extract(incoming, [&](term const& element) {
            return !element.use(expr.variable());
        });
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.input(), std::move(to_input));
    }

    void operator()(relation::intermediate::aggregate& expr, term_list incoming) {
        if (expr.group_keys().empty()) {
            // NOTE: the aggregation without group keys emits a row even if its input is empty,
            // so that even the constant terms must not go over it
            place_downstream(expr.output(), std::move(incoming));
            forward(expr.input(), {});
            return;
        }
        process_group_like(expr, std::move(incoming));
    }

    void operator()(relation::intermediate::distinct& expr, term_list incoming) {
        process_group_like(expr, std::move(incoming));
    }

    void operator()(relation::intermediate::limit& expr, term_list incoming) {
        // NOTE: the terms must not go over the limit unless they only use the group keys,
        // because they change which rows are in the row slice of each group
        process_group_like(expr, std::move(incoming));
    }

    void operator()(relation::intermediate::union_& expr, term_list incoming) {
        // NOTE: the terms can go to the inputs only if all their columns come from both of the inputs,
        // because each output row comes from either input
        auto movable = extract(incoming, [&](term const& element) {
            // NOTE: the terms may stay over the union if there are too many copies
            return available_on_union_inputs(expr, element) && acquire_copy(element);
        });
        place_downstream(expr.output(), std::move(incoming));

        term_list to_left {};
        term_list to_right {};
        for (auto&& element : movable) {
            to_left.emplace_back(element.rewrite([&](descriptor::variable const& variable) {
                return *find_union_mapping(expr, variable)->left();
            }));
            to_right.emplace_back(element.rewrite([&](descriptor::variable const& variable) {
                return *find_union_mapping(expr, variable)->right();
            }));
        }
        forward(expr.left(), std::move(to_left));
        forward(expr.right(), std::move(to_right));
    }

    void operator()(relation::intermediate::intersection& expr, term_list incoming) {
        // NOTE: this only emits the left rows, and it does not define which rows are emitted in each group,
        // so that filtering the left rows only selects one of the valid results for both `all` and `distinct`
        forward(expr.left(), std::move(incoming));
        forward(expr.right(), {});
    }

    void operator()(relation::intermediate::difference& expr, term_list incoming) {
        // NOTE: this only emits the left rows, and it does not define which rows are emitted in each group,
        // so that filtering the left rows only selects one of the valid results for both `all` and `distinct`
        forward(expr.left(), std::move(incoming));
        forward(expr.right(), {});
    }

    void operator()(relation::emit& expr, term_list incoming) {
        forward(expr.input(), std::move(incoming));
    }

    void operator()(relation::write& expr, term_list incoming) {
        forward(expr.input(), std::move(incoming));
    }

    void operator()(relation::intermediate::escape& expr, term_list incoming) {
        // selection cannot push over escape
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.input(), {});
    }

    void operator()(relation::buffer& expr, term_list incoming) {
        // NOTE: forward() brings the terms here only if all outputs can omit the rows not satisfying them
        forward(expr.input(), std::move(incoming));
    }

    void operator()(relation::intermediate::extension& expr, term_list incoming) {
        if (extension::relation::fence::is_instance(expr)) {
            operator()(unsafe_downcast<extension::relation::fence>(expr), std::move(incoming));
            return;
        }
        throw_exception(std::domain_error(string_builder {}
                << "unsupported operator: "
                << expr
                << string_builder::to_string));
    }

    void operator()(extension::relation::fence& expr, term_list incoming) {
        // selection can push over fence only if it can be executed in the upstream location
        auto to_input = extract(incoming, [&](term const& element) {
            return available_at(element, expr.upstream());
        });
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.input(), std::move(to_input));
    }

private:
    relation::graph_type& graph_;
    std::optional<remote::details::element_location> locations_;
    std::optional<std::size_t> rest_copied_size_;
    std::vector<task_info> tasks_;
    // NOTE: this pass does not change which input the variables come from, even if it moves or inserts filters
    stream_variable_availability availability_;

    /**
     * @brief acquires the room to copy the term.
     * @param element the term to copy
     * @return true if the term can be copied
     * @return false if there are too many copies
     */
    [[nodiscard]] bool acquire_copy(term const& element) {
        if (!rest_copied_size_) {
            return true;
        }
        auto size = element.size();
        if (size > *rest_copied_size_) {
            return false;
        }
        *rest_copied_size_ -= size;
        return true;
    }

    void schedule(relation::expression& expr, term_list terms) {
        tasks_.emplace_back(expr, std::move(terms));
    }

    /**
     * @brief returns whether or not a filter operator with the term can be executed in the given location.
     * @param element the term
     * @param location the location
     * @return true if both filter operators and the term are available in the location
     * @return false otherwise, or the locations of elements are not given
     */
    [[nodiscard]] bool available_at(
            term const& element,
            extension::relation::fence::location_id_type location) const {
        if (!locations_) {
            return false;
        }
        auto&& locations = *locations_;
        return locations(relation::expression_kind::filter).count(location) > 0
            && locations(element.expression()).count(location) > 0;
    }

    /**
     * @brief returns the upstream location of the nearest fence in the upstream of the given input.
     * @details This only follows `project` and `filter` operators, which pull_up_fence() can move fences across.
     * @param input the input port
     * @return the upstream location of the fence
     * @return empty if there is no such fence, or the locations of elements are not given
     */
    [[nodiscard]] std::optional<extension::relation::fence::location_id_type> find_upstream_fence_location(
            relation::expression::input_port_type const& input) const {
        if (!locations_) {
            return {};
        }
        for (auto port = input.opposite(); port;) {
            auto&& upstream = port->owner();
            if (extension::relation::fence::is_instance(upstream)) {
                return unsafe_downcast<extension::relation::fence>(upstream).upstream();
            }
            if (upstream.kind() != relation::expression_kind::project
                    && upstream.kind() != relation::expression_kind::filter) {
                return {};
            }
            port = upstream.input_ports()[0].opposite();
        }
        return {};
    }

    /**
     * @brief carries the terms to the upstream of the given input.
     * @param input the input port
     * @param terms the terms
     */
    void forward(relation::expression::input_port_type& input, term_list terms) {
        if (!input.opposite()) {
            throw_exception(std::domain_error(string_builder {}
                    << "orphaned port: "
                    << input
                    << string_builder::to_string));
        }
        auto&& next = input.opposite()->owner();

        if (next.kind() == relation::buffer::tag) {
            auto&& buffer = unsafe_downcast<relation::buffer>(next);
            // NOTE: if stop_with_primary() is enabled, the secondary outputs need only the rows
            // which the downstream of the primary output requires
            if (!buffer.stop_with_primary()
                    || input.opposite().get() != std::addressof(buffer.primary_output())) {
                // NOTE: the other outputs may require the rows not satisfying the terms,
                // so this always places all terms just after the buffer, and never processes its upstream
                place_downstream(*input.opposite(), std::move(terms));
                return;
            }
        }

        // reschedule with the upstream operator, even if there are no terms, to process its upstream
        schedule(next, std::move(terms));
    }

    /**
     * @brief places a filter of the term just after the given output.
     * @param output the output port
     * @param element the term
     */
    void place_downstream(relation::expression::output_port_type& output, term element) {
        auto&& selection = graph_.emplace<relation::filter>(element.release());
        auto&& downstream = *output.opposite();
        output.disconnect_from(downstream);
        selection.input().connect_to(output);
        selection.output().connect_to(downstream);
    }

    /**
     * @brief places filters of the terms just after the given output.
     * @details This places the filter of each term just after the output, in the order of the list,
     *      so that the filter of the last term becomes the nearest to the output (the most upstream),
     *      and the filter of the first term becomes the farthest from it (the most downstream):
     *      `output - filter(terms[n-1]) - ... - filter(terms[0]) - (the original downstream)`.
     * @param output the output port
     * @param terms the terms
     */
    void place_downstream(relation::expression::output_port_type& output, term_list terms) {
        for (auto&& element : terms) {
            place_downstream(output, std::move(element));
        }
    }

    /**
     * @brief returns a predicate which tests whether or not the term can be evaluated on the given input.
     * @param input the input port
     * @return the predicate
     */
    [[nodiscard]] std::function<bool(term const&)> available_on(
            relation::expression::input_port_type const& input) const {
        return [this, &input](term const& element) {
            auto&& uses = element.uses();
            return std::all_of(uses.begin(), uses.end(), [&](auto&& use) {
                return availability_.contains(input, use);
            });
        };
    }

    /**
     * @brief extracts the terms which can be evaluated on the left or right input of the join.
     * @details The terms available on both inputs are carried to each of them.
     * @param terms the terms
     * @param expr the target join
     * @param to_left the destination of the terms for the left input
     * @param to_right the destination of the terms for the right input
     */
    void extract_for_inputs(
            term_list& terms,
            relation::intermediate::join const& expr,
            term_list& to_left,
            term_list& to_right) {
        auto left = extract(terms, available_on(expr.left()));
        auto both = extract(left, available_on(expr.right()));
        for (auto&& element : both) {
            // NOTE: evaluating it only on the left input is enough, the copy is just to reduce the right rows
            if (acquire_copy(element)) {
                to_right.emplace_back(element.clone());
            }
        }
        append(to_left, std::move(left));
        append(to_left, std::move(both));
        append(to_right, extract(terms, available_on(expr.right())));
    }

    [[nodiscard]] static relation::intermediate::union_::mapping const* find_union_mapping(
            relation::intermediate::union_ const& expr,
            descriptor::variable const& variable) {
        auto&& mappings = expr.mappings();
        auto found = std::find_if(mappings.begin(), mappings.end(), [&](auto&& mapping) {
            return mapping.destination() == variable;
        });
        return found == mappings.end() ? nullptr : std::addressof(*found);
    }

    [[nodiscard]] static bool available_on_union_inputs(
            relation::intermediate::union_ const& expr,
            term const& element) {
        auto&& uses = element.uses();
        return std::all_of(uses.begin(), uses.end(), [&](auto&& use) {
            auto* mapping = find_union_mapping(expr, use);
            return mapping != nullptr && mapping->left() && mapping->right();
        });
    }

    template<class Expr>
    void process_column_definitions(
            Expr& expr,
            term_list incoming,
            std::optional<extension::relation::fence::location_id_type> fence_location = {}) {
        // pass terms only using the input columns
        auto to_input = extract(incoming, [&](term const& element) {
            auto&& columns = expr.columns();
            return std::none_of(columns.begin(), columns.end(), [&](auto&& column) {
                return element.use(column.variable());
            });
        });
        if (fence_location) {
            /*
             * Reorders the terms as follows, preserving the order of terms in each group:
             *   [the terms which cannot be executed in the upstream of the fence..., the ones which can...]
             * (std::stable_partition() moves the terms satisfying the predicate to the front.)
             *
             * Because place_downstream() places the last term nearest to the output,
             * the filters are placed as follows:
             *   operator - (the filters which can be executed in the upstream of the fence)
             *            - (the filters which cannot) - ..
             *
             * Then, if pull_up_fence() can move the fence down to just after the operator, it can also take in
             * all of the former filters, so that it maximizes the filters executed in the upstream location.
             */
            std::stable_partition(incoming.begin(), incoming.end(), [&](term const& element) {
                return !available_at(element, *fence_location);
            });
        }
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.input(), std::move(to_input));
    }

    template<class Expr>
    void process_group_like(Expr& expr, term_list incoming) {
        // pass terms only using the group keys
        auto to_input = extract(incoming, [&](term const& element) {
            return element.use_only(expr.group_keys());
        });
        place_downstream(expr.output(), std::move(incoming));
        forward(expr.input(), std::move(to_input));
    }
};

} // namespace

void push_down_selections(
        relation::graph_type& graph,
        std::optional<remote::details::element_location> locations,
        std::optional<std::size_t> max_copied_size) {
    engine e { graph, std::move(locations), max_copied_size };
    e.process();
}

} // namespace yugawara::analyzer::details
