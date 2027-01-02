#include <yugawara/analyzer/details/intermediate_plan_optimizer_options.h>

#include <yugawara/analyzer/parametric_index_estimator.h>

namespace yugawara::analyzer::details {

using ::takatori::util::maybe_shared_ptr;

runtime_feature_set& intermediate_plan_optimizer_options::runtime_features() noexcept {
    return runtime_features_;
}

runtime_feature_set const& intermediate_plan_optimizer_options::runtime_features() const noexcept {
    return runtime_features_;
}

analyzer::index_estimator const& intermediate_plan_optimizer_options::index_estimator() const noexcept {
    if (index_estimator_) {
        return *index_estimator_;
    }
    static parametric_index_estimator const default_estimator {};
    return default_estimator;
}

intermediate_plan_optimizer_options& intermediate_plan_optimizer_options::index_estimator(
        maybe_shared_ptr<analyzer::index_estimator const> estimator) noexcept {
    index_estimator_ = std::move(estimator);
    return *this;
}

analyzer::index_selection_parameters& intermediate_plan_optimizer_options::index_selection_parameters() noexcept {
    return index_selection_parameters_;
}

analyzer::index_selection_parameters const& intermediate_plan_optimizer_options::index_selection_parameters() const noexcept {
    return index_selection_parameters_;
}

analyzer::search_key_restriction& intermediate_plan_optimizer_options::search_key_restriction() noexcept {
    return search_key_restriction_;
}

analyzer::search_key_restriction const& intermediate_plan_optimizer_options::search_key_restriction() const noexcept {
    return search_key_restriction_;
}

bool& intermediate_plan_optimizer_options::enable_disjunction_range_hinting() noexcept {
    return enable_disjunction_range_hinting_;
}

bool intermediate_plan_optimizer_options::enable_disjunction_range_hinting() const noexcept {
    return enable_disjunction_range_hinting_;
}

bool& intermediate_plan_optimizer_options::enable_external_variable_inlining() noexcept {
    return enable_external_variable_inlining_;
}

bool intermediate_plan_optimizer_options::enable_external_variable_inlining() const noexcept {
    return enable_external_variable_inlining_;
}
std::size_t& intermediate_plan_optimizer_options::max_partial_limit_count() noexcept {
    return max_partial_limit_count_;
}

std::size_t intermediate_plan_optimizer_options::max_partial_limit_count() const noexcept {
    return max_partial_limit_count_;
}

std::optional<std::size_t>& intermediate_plan_optimizer_options::max_expression_growth() noexcept {
    return max_expression_growth_;
}

std::optional<std::size_t> const& intermediate_plan_optimizer_options::max_expression_growth() const noexcept {
    return max_expression_growth_;
}

bool& intermediate_plan_optimizer_options::enable_filter_combining() noexcept {
    return enable_filter_combining_;
}

bool intermediate_plan_optimizer_options::enable_filter_combining() const noexcept {
    return enable_filter_combining_;
}

bool& intermediate_plan_optimizer_options::enable_optimizer_hints() noexcept {
    return enable_optimizer_hints_;
}

bool intermediate_plan_optimizer_options::enable_optimizer_hints() const noexcept {
    return enable_optimizer_hints_;
}

remote::location_options& intermediate_plan_optimizer_options::location_options() noexcept {
    return location_options_;
}

remote::location_options const& intermediate_plan_optimizer_options::location_options() const noexcept {
    return location_options_;
}

} // namespace yugawara::analyzer::details
