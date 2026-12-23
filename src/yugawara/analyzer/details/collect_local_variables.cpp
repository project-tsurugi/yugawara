#include "collect_local_variables.h"

#include <optional>
#include <utility>

#include <takatori/scalar/dispatch.h>
#include <takatori/scalar/walk.h>

#include <takatori/relation/intermediate/dispatch.h>
#include <takatori/relation/step/dispatch.h>

#include <takatori/util/clonable.h>
#include <takatori/util/downcast.h>
#include <takatori/util/exception.h>
#include <takatori/util/string_builder.h>

#include "classify_expression.h"
#include "count_elements.h"
#include "inline_variables.h"
#include "query_size_limit_error.h"

namespace yugawara::analyzer::details {

namespace {

class engine {
public:
    explicit engine(bool always_inline, std::optional<std::size_t> max_growth) noexcept :
        always_inline_ { always_inline },
        max_growth_ { max_growth }
    {}

    void process(::takatori::util::ownership_reference<::takatori::scalar::expression> target) {
        if (auto expr = target.find()) {
            if (auto replacement = dispatch(*expr)) {
                target.set(std::move(replacement));
            }
        }
    }

    void process(::takatori::relation::graph_type& target) {
        for (auto&& node : target) {
            dispatch(node);
        }
    }

    void dispatch(::takatori::relation::expression& expression) {
        if (::takatori::relation::is_available_in_intermediate_plan(expression.kind())) {
            ::takatori::relation::intermediate::dispatch(*this, expression);
        } else {
            ::takatori::relation::step::dispatch(*this, expression);
        }
    }

    void operator()(::takatori::relation::expression& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::find& expression) {
        process_search_keys(expression.keys());
    }

    void operator()(::takatori::relation::scan& expression) {
        process_search_keys(expression.lower().keys());
        process_search_keys(expression.upper().keys());
    }

    void operator()(::takatori::relation::intermediate::join& expression) {
        process_search_keys(expression.lower().keys());
        process_search_keys(expression.upper().keys());
        if (auto expr = expression.condition()) {
            if (auto replacement = dispatch(*expr)) {
                expression.condition(std::move(replacement));
            }
        }
    }

    void operator()(::takatori::relation::join_find& expression) {
        process_search_keys(expression.keys());
        if (auto expr = expression.condition()) {
            if (auto replacement = dispatch(*expr)) {
                expression.condition(std::move(replacement));
            }
        }
    }

    void operator()(::takatori::relation::join_scan& expression) {
        process_search_keys(expression.lower().keys());
        process_search_keys(expression.upper().keys());
        if (auto expr = expression.condition()) {
            if (auto replacement = dispatch(*expr)) {
                expression.condition(std::move(replacement));
            }
        }
    }

    void operator()(::takatori::relation::apply& expression) {
        process_expression_list(expression.arguments());
    }

    void operator()(::takatori::relation::project& expression) {
        for (auto&& column : expression.columns()) {
            if (auto replacement = dispatch(column.value())) {
                column.value(std::move(replacement));
            }
        }
    }

    void operator()(::takatori::relation::filter& expression) {
        if (auto replacement = dispatch(expression.condition())) {
            expression.condition(std::move(replacement));
        }
    }

    void operator()(::takatori::relation::buffer& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::identify& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::intermediate::aggregate& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::intermediate::distinct& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::intermediate::limit& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::intermediate::union_& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::intermediate::intersection& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::intermediate::difference& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::emit& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::write& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::values& expression) {
        for (auto&& tuple : expression.rows()) {
            process_expression_list(tuple.elements());
        }
    }

    void operator()(::takatori::relation::intermediate::escape& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::step::join& expression) {
        if (auto expr = expression.condition()) {
            if (auto replacement = dispatch(*expr)) {
                expression.condition(std::move(replacement));
            }
        }
    }

    void operator()(::takatori::relation::step::aggregate& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::step::intersection& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::step::difference& expression) {
        (void) expression;

    }

    void operator()(::takatori::relation::step::flatten& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::step::take_flat& expression) {
        (void) expression;

    }

    void operator()(::takatori::relation::step::take_group& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::step::take_cogroup& expression) {
        (void) expression;
    }

    void operator()(::takatori::relation::step::offer& expression) {
        (void) expression;
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> dispatch(::takatori::scalar::expression& expression) {
        return ::takatori::scalar::dispatch(*this, expression);
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::expression& expression) {
        (void) expression;
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::immediate& expression) {
        (void) expression;
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::variable_reference& expression) {
        (void) expression;
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::unary& expression) {
        if (auto replacement = dispatch(expression.operand())) {
            expression.operand(std::move(replacement));
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::cast& expression) {
        if (auto replacement = dispatch(expression.operand())) {
            expression.operand(std::move(replacement));
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::binary& expression) {
        if (auto replacement = dispatch(expression.left())) {
            expression.left(std::move(replacement));
        }
        if (auto replacement = dispatch(expression.right())) {
            expression.right(std::move(replacement));
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::compare& expression) {
        if (auto replacement = dispatch(expression.left())) {
            expression.left(std::move(replacement));
        }
        if (auto replacement = dispatch(expression.right())) {
            expression.right(std::move(replacement));
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::match& expression) {
        if (auto replacement = dispatch(expression.input())) {
            expression.input(std::move(replacement));
        }
        if (auto replacement = dispatch(expression.pattern())) {
            expression.pattern(std::move(replacement));
        }
        if (auto replacement = dispatch(expression.escape())) {
            expression.escape(std::move(replacement));
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::conditional& expression) {
        for (auto&& alternative : expression.alternatives()) {
            if (auto replacement = dispatch(alternative.condition())) {
                alternative.condition(std::move(replacement));
            }
            if (auto replacement = dispatch(alternative.body())) {
                alternative.body(std::move(replacement));
            }
        }
        if (auto otherwise = expression.default_expression()) {
            if (auto replacement = dispatch(*otherwise)) {
                expression.default_expression(std::move(replacement));
            }
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::coalesce& expression) {
        process_expression_list(expression.alternatives());
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::let& expression) {
        // first, process the innermost expressions
        for (auto&& decl : expression.variables()) {
            if (auto replacement = dispatch(decl.value())) {
                decl.value(std::move(replacement));
            }
        }
        if (auto replacement = dispatch(expression.body())) {
            expression.body(std::move(replacement));
        }

        // then, replace the declared variables if it is needed
        inline_variables inliner {};
        auto&& variables = expression.variables();
        for (auto iter = variables.begin(); iter != variables.end();) {
            auto&& decl = *iter;
            if (!inliner.empty()) {
                inliner.apply(decl.ownership_value());
            }
            if (is_inline_target(decl.value())) {
                // NOTE: the preceding variables are already expanded in this value, so that its size is fixed here
                auto reference_count = count_references(expression, iter);
                acquire_copies(decl.value(), reference_count, expression.region());
                inliner.declare(std::move(decl.variable()), decl.release_value(), reference_count);
                iter = variables.erase(iter);
                continue;
            }
            ++iter;
        }
        if (!inliner.empty()) {
            inliner.apply(expression.ownership_body());
        }
        if (expression.variables().empty()) {
            return expression.release_body();
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::function_call& expression) {
        process_expression_list(expression.arguments());
        return {};
    }

private:
    bool always_inline_ {};
    std::optional<std::size_t> max_growth_ {};
    std::size_t growth_ {};

    /**
     * @brief counts the references of the variable, in the succeeding declarations and the body.
     */
    template<class Iterator>
    [[nodiscard]] static std::size_t count_references(::takatori::scalar::let const& expression, Iterator position) {
        std::size_t result = 0;
        auto&& variable = position->variable();
        auto counter = [&](::takatori::scalar::expression const& e) {
            if (e.kind() == ::takatori::scalar::variable_reference::tag
                    && ::takatori::util::unsafe_downcast<::takatori::scalar::variable_reference>(e).variable() == variable) {
                ++result;
            }
        };
        auto rest = expression.variables().end() - position;
        for (; rest > 1; --rest) {
            ++position;
            ::takatori::scalar::walk(counter, std::as_const(position->value()));
        }
        ::takatori::scalar::walk(counter, expression.body());
        return result;
    }

    /**
     * @brief tests whether the value can be copied, before creating the copies.
     * @details The copies replace the references, so that each of them adds `size - 1` expressions.
     *      The last reference takes the value itself.
     * @throws query_size_limit_error if the expressions grow too much
     */
    void acquire_copies(
            ::takatori::scalar::expression const& value,
            std::size_t reference_count,
            ::takatori::document::region const& region) {
        if (!max_growth_ || reference_count <= 1) {
            return;
        }
        auto size = count_elements(value).elements - 1;
        if (size > (*max_growth_ - growth_) / (reference_count - 1)) {
            using ::takatori::util::string_builder;
            ::takatori::util::throw_exception(query_size_limit_error {
                    string_builder {}
                            << "the scalar expression is too large: "
                            << "the total number of expressions added by expanding nested expressions "
                            << "(NULLIF, CASE, BETWEEN, IN, etc.) must be less than or equal to " << *max_growth_
                            << string_builder::to_string,
                    region,
            });
        }
        growth_ += size * (reference_count - 1);
    }

    [[nodiscard]] bool is_inline_target(::takatori::scalar::expression const& expr) const {
        if (always_inline_) {
            return true;
        }
        auto classes = classify_expression(expr);
        if (classes.contains(expression_class::variable_declaration)) {
            return false;
        }
        return classes.contains(expression_class::trivial);
    }

    template<class T>
    void process_search_keys(::takatori::tree::tree_fragment_vector<T>& keys) {
        for (auto&& key : keys) {
            if (auto replacement = dispatch(key.value())) {
                key.value(std::move(replacement));
            }
        }
    }

    void process_expression_list(::takatori::tree::tree_element_vector<::takatori::scalar::expression>& list) {
        for (auto iter = list.begin(); iter != list.end(); ++iter) {
            if (auto replacement = dispatch(*iter)) {
                (void) list.exchange(iter, std::move(replacement));
            }
        }
    }
};

} // namespace

void collect_local_variables(
        ::takatori::relation::graph_type& graph,
        bool always_inline,
        std::optional<std::size_t> max_growth) {
    engine e { always_inline, max_growth };
    e.process(graph);
}

void collect_local_variables(
        ::takatori::util::ownership_reference<::takatori::scalar::expression> expression,
        bool always_inline,
        std::optional<std::size_t> max_growth) {
    engine e { always_inline, max_growth };
    e.process(std::move(expression));
}

} // namespace yugawara::analyzer::details
