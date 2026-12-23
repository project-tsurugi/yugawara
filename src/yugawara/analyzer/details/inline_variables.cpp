#include "inline_variables.h"

#include <stdexcept>

#include <takatori/scalar/dispatch.h>

#include <takatori/util/clonable.h>
#include <takatori/util/exception.h>

namespace yugawara::analyzer::details {

using ::takatori::util::throw_exception;

namespace {

class engine {
public:
    explicit engine(inline_variables::map_type& replacements) noexcept :
        replacements_ { replacements }
    {}

    void process(::takatori::util::ownership_reference<::takatori::scalar::expression> target) {
        if (auto expr = target.find()) {
            auto replacement = dispatch(*expr);
            if (replacement) {
                target.set(std::move(replacement));
            }
        }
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
        auto found = replacements_.find(expression.variable().reference());
        if (found == replacements_.end()) {
            return {};
        }
        auto&& entry = found.value();
        if (entry.reference_count == 0) {
            throw_exception(std::logic_error { "inconsistent number of variable references" });
        }
        --entry.reference_count;
        if (entry.reference_count == 0) {
            // NOTE: this is the last reference
            return std::move(entry.replacement);
        }
        return ::takatori::util::clone_unique(entry.replacement);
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
        apply_list(expression.alternatives());
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::let& expression) {
        for (auto&& decl : expression.variables()) {
            if (auto replacement = dispatch(decl.value())) {
                decl.value(std::move(replacement));
            }
        }
        if (auto replacement = dispatch(expression.body())) {
            expression.body(std::move(replacement));
        }
        return {};
    }

    [[nodiscard]] std::unique_ptr<::takatori::scalar::expression> operator()(::takatori::scalar::function_call& expression) {
        apply_list(expression.arguments());
        return {};
    }

private:
    inline_variables::map_type& replacements_;

    void apply_list(::takatori::tree::tree_element_vector<::takatori::scalar::expression>& list) {
        for (auto iter = list.begin(); iter != list.end(); ++iter) {
            if (auto replacement = dispatch(*iter)) {
                (void) list.exchange(iter, std::move(replacement));
            }
        }
    }
};

} // namespace

bool inline_variables::empty() const noexcept {
    return replacements_.empty();
}

void inline_variables::reserve(std::size_t size) {
    variables_.reserve(size);
    replacements_.reserve(size);
}

void inline_variables::declare(
        ::takatori::descriptor::variable variable,
        std::unique_ptr<::takatori::scalar::expression> replacement,
        std::size_t reference_count) {
    auto key = variable.reference();
    if (!replacements_.contains(key)) {
        variables_.emplace_back(std::move(variable));
    }
    replacements_.emplace(key, entry_type { std::move(replacement), reference_count });
}

void inline_variables::apply(::takatori::util::ownership_reference<::takatori::scalar::expression> target) {
    engine e { replacements_ };
    e.process(std::move(target));
}

} // namespace yugawara::analyzer::details
