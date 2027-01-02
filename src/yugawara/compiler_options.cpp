#include <yugawara/compiler_options.h>

#include <yugawara/storage/configurable_provider.h>

namespace yugawara {

using ::takatori::util::maybe_shared_ptr;

compiler_options::compiler_options(
        maybe_shared_ptr<storage::prototype_processor> storage_processor,
        maybe_shared_ptr<analyzer::index_estimator const> index_estimator) noexcept :
    storage_processor_ { std::move(storage_processor) },
    index_estimator_ { std::move(index_estimator) }
{}

compiler_options::compiler_options(
        runtime_feature_set  runtime_features,
        maybe_shared_ptr<storage::prototype_processor> storage_processor,
        maybe_shared_ptr<analyzer::index_estimator const> index_estimator) noexcept :
    runtime_features_ { runtime_features },
    storage_processor_ { std::move(storage_processor) },
    index_estimator_ { std::move(index_estimator) }
{}

runtime_feature_set& compiler_options::runtime_features() noexcept {
    return runtime_features_;
}

runtime_feature_set const& compiler_options::runtime_features() const noexcept {
    return runtime_features_;
}

restricted_feature_set& compiler_options::restricted_features() noexcept {
    return restricted_features_;
}

restricted_feature_set const& compiler_options::restricted_features() const noexcept {
    return restricted_features_;
}

maybe_shared_ptr<storage::prototype_processor> compiler_options::storage_processor() const noexcept {
    return storage_processor_;
}

compiler_options& compiler_options::storage_processor(maybe_shared_ptr<storage::prototype_processor> storage_processor) noexcept {
storage_processor_ = std::move(storage_processor);
return *this;
}

maybe_shared_ptr<analyzer::index_estimator const> compiler_options::index_estimator() const noexcept {
    return index_estimator_;
}

compiler_options& compiler_options::index_estimator(maybe_shared_ptr<analyzer::index_estimator const> estimator) noexcept {
    index_estimator_ = std::move(estimator);
    return *this;
}

analyzer::index_selection_parameters& compiler_options::index_selection_parameters() noexcept {
    return index_selection_parameters_;
}

analyzer::index_selection_parameters const& compiler_options::index_selection_parameters() const noexcept {
    return index_selection_parameters_;
}

analyzer::search_key_restriction& compiler_options::search_key_restriction() noexcept {
    return search_key_restriction_;
}

analyzer::search_key_restriction const& compiler_options::search_key_restriction() const noexcept {
    return search_key_restriction_;
}

bool& compiler_options::enable_disjunction_range_hinting() noexcept {
    return enable_disjunction_range_hinting_;
}

bool compiler_options::enable_disjunction_range_hinting() const noexcept {
    return enable_disjunction_range_hinting_;
}

bool& compiler_options::enable_external_variable_inlining() noexcept {
    return enable_external_variable_inlining_;
}

bool compiler_options::enable_external_variable_inlining() const noexcept {
    return enable_external_variable_inlining_;
}

bool& compiler_options::enable_filter_combining() noexcept {
    return enable_filter_combining_;
}

bool compiler_options::enable_filter_combining() const noexcept {
    return enable_filter_combining_;
}

bool& compiler_options::enable_write_read_isolation() noexcept {
    return enable_write_read_isolation_;
}

bool compiler_options::enable_write_read_isolation() const noexcept {
    return enable_write_read_isolation_;
}

bool& compiler_options::enable_optimizer_hints() noexcept {
    return enable_optimizer_hints_;
}

bool compiler_options::enable_optimizer_hints() const noexcept {
    return enable_optimizer_hints_;
}

::yugawara::query_size_limits& compiler_options::query_size_limits() noexcept {
    return query_size_limits_;
}

::yugawara::query_size_limits const& compiler_options::query_size_limits() const noexcept {
    return query_size_limits_;
}

std::size_t& compiler_options::max_partial_limit_count() noexcept {
    return max_partial_limit_count_;
}

std::size_t compiler_options::max_partial_limit_count() const noexcept {
    return max_partial_limit_count_;
}

remote::location_options& compiler_options::location_options() noexcept {
    return location_options_;
}

remote::location_options const& compiler_options::location_options() const noexcept {
    return location_options_;
}

maybe_shared_ptr<remote::symbol_location_query const>& compiler_options::symbol_location_query() noexcept {
    return location_options_.symbol_location_query();
}

maybe_shared_ptr<remote::symbol_location_query const> const& compiler_options::symbol_location_query() const noexcept {
    return location_options_.symbol_location_query();
}

} // namespace yugawara