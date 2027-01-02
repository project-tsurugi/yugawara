#include "rewrite_join.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <cstdlib>

#include <takatori/scalar/binary_operator.h>

#include <takatori/relation/scan.h>
#include <takatori/relation/join_scan.h>
#include <takatori/relation/join_find.h>
#include <takatori/relation/intermediate/join.h>

#include <takatori/relation/filter.h>

#include <takatori/util/assertion.h>
#include <takatori/util/downcast.h>
#include <takatori/util/optional_ptr.h>

#include <yugawara/analyzer/balanced_binary.h>
#include <yugawara/binding/extract.h>
#include <yugawara/binding/factory.h>
#include <yugawara/storage/provider.h>

#include "boolean_constants.h"
#include "collect_stream_variables.h"
#include "index_candidate.h"
#include "scan_key_collector.h"
#include "search_key_type_checker.h"
#include "remove_orphaned_elements.h"
#include "rewrite_criteria.h"

namespace yugawara::analyzer::details {

namespace scalar = ::takatori::scalar;
namespace relation = ::takatori::relation;

using ::takatori::relation::join_kind;
using ::takatori::relation::join_kind_set;
using ::takatori::relation::intermediate::join_hint;
using ::takatori::relation::intermediate::join_hint_kind;
using ::takatori::util::ownership_reference;
using ::takatori::util::optional_ptr;
using ::takatori::util::sequence_view;
using ::takatori::util::unsafe_downcast;

using expression_ref = ownership_reference<scalar::expression>;

namespace {

class engine {
public:
    explicit engine(
            index_estimator const& index_estimator,
            index_selection_parameters const& parameters,
            flow_volume_info const& flow_volume,
            bool allow_join_scan,
            search_key_restriction const& restriction) :
        index_estimator_ { index_estimator },
        parameters_ { parameters },
        flow_volume_ { flow_volume },
        allow_join_scan_ { allow_join_scan },
        restriction_ { restriction }
    {}

    void process(relation::graph_type& graph) {
        work_graph_.clear();
        type_checker_.reset();
        for (auto&& expr : graph) {
            if (expr.kind() == relation::intermediate::join::tag) {
                auto&& join = unsafe_downcast<relation::intermediate::join>(expr);
                // NOTE: the join with end-points is already rewritten (by collect_join_keys) or built by other front-ends
                if (!join.lower() && !join.upper()) {
                    if (restriction_ && !type_checker_) {
                        // NOTE: the join condition may refer to any variables in the upstream, and rewriting joins
                        // never declares new variables, so that the types are computed only once for the graph
                        type_checker_.emplace(restriction_);
                        type_checker_->resolve(graph);
                    }
                    process(join);
                }
            }
        }
        install(graph);
    }

private:
    /// @brief the join input to rewrite as an index access.
    enum class join_side {
        /// @brief the left input, which requires to swap the join inputs.
        left,
        /// @brief the right input.
        right,
    };

    /**
     * @brief an index candidate for the current join.
     * @details The terms point to the elements in the scan_key_collector of the current join,
     *      so that this must not outlive it.
     */
    struct candidate {
        std::reference_wrapper<relation::scan> scan;
        join_side side;
        index_candidate access;
        std::vector<relation::filter*> filters;

        /// @brief the key column which has an equivalent condition with the opposite input (e.g. `L.x = R.x`),
        ///     or empty if there is no such column (see find_join_key()).
        optional_ptr<storage::column const> join_key;
    };

    /// @brief how we can read a join input only by its own conditions, if we read it first.
    /// @details The larger value is better.
    enum class leading_access_kind {
        /// @brief we cannot expect to narrow the input enough: it may require a full scan.
        unknown = 0,

        /// @brief reads only a range on the join column (e.g. `R.x < 10` for `L.x = R.x`).
        /// @attention This does not include the ranges on the other columns, because we cannot decide whether
        ///     it is better to read the input first without the number of rows.
        join_key_range,

        /// @brief reads at most one row (e.g. `R.pk = 1`).
        single_row,
    };

    /// @brief the estimation result of individual join inputs.
    struct input_estimation {
        /// @brief the best candidate to search this input for each row of the opposite input,
        ///     or empty if there are no available indices.
        std::optional<candidate> best {};

        /// @brief the best way to read this input first.
        /// @details This may be available on the different index from the best candidate above,
        ///     because the later passes choose the index again in this case (see rewrite_scan()).
        leading_access_kind leading_access { leading_access_kind::unknown };
    };

    index_estimator const& index_estimator_;
    index_selection_parameters const& parameters_;
    flow_volume_info const& flow_volume_;
    bool allow_join_scan_;
    search_key_restriction const& restriction_;

    /// @brief decides whether the values are available as the search keys, or empty to accept values of any types.
    std::optional<search_key_type_checker> type_checker_ {};

    relation::graph_type work_graph_ {};

    void process(relation::intermediate::join& expr) {
        if (auto&& hint = expr.hint()) {
            if (hint->kind() != join_hint_kind::index_join) {
                // NOTE: this only rewrites joins into index joins
                return;
            }
            if (process_hinted(expr, *hint)) {
                return;
            }
            // NOTE: we cannot respect the hint, so that we choose the join method as if it is not specified
        }
        // NOTE: the collectors and the candidate are only valid while processing the current join
        scan_key_collector right_collector { type_checker() };
        scan_key_collector left_collector { type_checker() };
        // NOTE: we estimate both inputs, and then rewrite only one of them (see select_input())
        auto right = estimate_right(expr, right_collector);
        auto left = estimate_left(expr, left_collector);
        auto&& selected = select_input(expr, left, right);
        // NOTE: if the search keys are same for every row of the opposite input (e.g. "R.x < 100" or "R.x = 1"),
        // the index join would read the same rows again and again, so that we leave the join as is.
        // The later passes will read them only once (see rewrite_scan()),
        // and join them by the other methods (see collect_join_keys()).
        // We test it after choosing the best one, to avoid falling back to the index of the other input,
        // because we cannot be sure that the best input is small enough to read it first
        if (selected && depends_on_opposite(selected->access.terms)) {
            rewrite(expr, *selected);
        }
    }

    /**
     * @brief rewrites the join to search an index of the right input, which the hint accepts.
     * @param expr the target join
     * @param hint the hint to use an index of the right input
     * @return true if the join was rewritten
     * @return false if there are no available indices, and then this does not change the join
     */
    bool process_hinted(relation::intermediate::join& expr, join_hint const& hint) {
        scan_key_collector collector { type_checker() };
        auto right = estimate_right(expr, collector, hint);
        if (!right.best) {
            return false;
        }
        rewrite(expr, *right.best);
        return true;
    }

    /**
     * @brief returns whether the hint accepts the index of the right input.
     * @param hint the hint to use an index
     * @param index the index of the right input
     */
    static bool accepts(join_hint const& hint, storage::index const& index) {
        using kind = join_hint::index_kind_type;
        switch (hint.index_kind()) {
            case kind::any: return true;
            case kind::primary: return index.features().contains(storage::index_feature::primary);
            case kind::specified: {
                auto specified = binding::extract_if<storage::index>(*hint.index());
                return specified && specified.get() == std::addressof(index);
            }
        }
        std::abort();
    }

    /**
     * @brief selects the join input to rewrite as an index access.
     * @param expr the target join
     * @param left the estimation result of the left input
     * @param right the estimation result of the right input
     * @return the candidate to use, or empty if the join should not use any indices
     */
    std::optional<candidate>& select_input(
            relation::intermediate::join const& expr,
            input_estimation& left,
            input_estimation& right) const {
        if (!left.best) {
            return right.best;
        }
        if (!right.best) {
            return left.best;
        }
        // NOTE: both inputs have available indices, so that we decide which input to read first

        // if either input is estimated to provide at most one row only by constants (e.g. "R.pk = 1"),
        // we read that input first, and then search the index of the opposite input just once.
        // If both inputs are so, the order of the tests does not matter, because we only read a few rows anyway
        using kind = leading_access_kind;
        if (left.leading_access == kind::single_row) {
            return right.best;
        }
        if (right.leading_access == kind::single_row) {
            return left.best;
        }
        // if only one of the inputs has its own range on the join column (e.g. "L.x = R.x AND R.x < 10"),
        // and the other input is also available to search by the join condition, we read the former input first.
        // Otherwise, we would read the whole of the other input.
        // NOTE: here, the larger one is always join_key_range, and the other is unknown
        if (left.leading_access > right.leading_access && right.best->join_key) {
            return right.best;
        }
        if (right.leading_access > left.leading_access && left.best->join_key) {
            return left.best;
        }
        // if the scores are same, is_better() returns false and then we prefer the right input,
        // which does not swap the join inputs
        return is_better(expr, right.best, *left.best) ? left.best : right.best;
    }

    [[nodiscard]] optional_ptr<search_key_type_checker> type_checker() noexcept {
        if (type_checker_) {
            return *type_checker_;
        }
        return {};
    }

    void install(relation::graph_type& graph) {
        relation::merge_into(std::move(work_graph_), graph);
        work_graph_.clear();

        remove_orphaned_elements(graph);
    }

    [[nodiscard]] input_estimation estimate_left(
            relation::intermediate::join& expr,
            scan_key_collector& collector) {
        // rewriting the left input requires to swap the join inputs (see apply_result()),
        // and only the inner join keeps its semantics after that
        static constexpr join_kind_set allow {
                join_kind::inner,
        };
        if (!allow.contains(expr.operator_kind())) {
            return {};
        }
        return estimate_input(expr, join_side::left, collector);
    }

    [[nodiscard]] input_estimation estimate_right(
            relation::intermediate::join& expr,
            scan_key_collector& collector,
            optional_ptr<join_hint const> hint = {}) {
        // the join kinds that join_find and join_scan can represent with the right input as the index side
        static constexpr join_kind_set allow {
                join_kind::inner,
                join_kind::semi,
                join_kind::anti,
                join_kind::left_outer,
                join_kind::left_outer_at_most_one,
        };
        if (!allow.contains(expr.operator_kind())) {
            return {};
        }
        // NOTE: the filters between the scan and the join only refer the columns of the scan,
        // so that merging them into the join condition never changes the result for the join kinds above.
        // Note that, this is not true for NAAJ (Null-Aware Anti-Join), whose result depends on whether
        // the input has nulls, so that it must not be added into the join kinds above without care.
        return estimate_input(expr, join_side::right, collector, hint);
    }

    /**
     * @brief estimates the indices for the scan on the given join input.
     * @param expr the target join
     * @param side the join input to estimate
     * @param collector the collector for the join input
     * @param hint the hint to restrict the indices, or empty to estimate all indices
     * @return the estimation result of the join input
     */
    [[nodiscard]] input_estimation estimate_input(
            relation::intermediate::join& expr,
            join_side side,
            scan_key_collector& collector,
            optional_ptr<join_hint const> hint = {}) {
        std::vector<relation::filter*> filters {};
        auto scan = find_scan(input(expr, side), filters);
        if (!scan || !collector(*scan, scan_key_collector::scope::join)) {
            return {};
        }
        auto storages = collector.table().owner();
        if (!storages) {
            // there are no index information
            return {};
        }
        // NOTE: each_table_index() may hold a lock of the provider, so that we only collect the indices in it
        std::vector<std::shared_ptr<storage::index const>> indices {};
        storages->each_table_index(
                collector.table(),
                [&](std::string_view, std::shared_ptr<storage::index const> const& entry) {
                    indices.emplace_back(entry);
                });
        // NOTE: this only collects the conditions in the filters of this input, to test whether it has its own range.
        // The other collector may hide them by the conditions with the opposite input (e.g. "R.x < L.y AND R.x < 10")
        scan_key_collector own_collector { type_checker() };
        // We ignore the result, because the collector just provides no terms if there are no such conditions
        (void) own_collector(*scan, scan_key_collector::scope::scan);
        input_estimation result {};
        for (auto&& entry : indices) {
            auto current = estimate_candidate(*scan, *entry, collector, side, filters);
            if (!current) {
                continue;
            }
            // NOTE: the hint never accepts the candidates which read the same rows for every row of the opposite input,
            // so that we reject them before choosing the best one, unlike the case without hints (see process())
            if (hint && (!accepts(*hint, *entry) || !depends_on_opposite(current->access.terms))) {
                continue;
            }
            result.leading_access = std::max(result.leading_access, estimate_leading_access(*current, own_collector));
            // FIXME: use more statistics of individual join inputs
            if (is_better(expr, result.best, *current)) {
                result.best = std::move(current);
            }
        }
        return result;
    }

    static optional_ptr<relation::scan> find_scan(
            relation::expression::input_port_type& input,
            std::vector<relation::filter*>& filters) {
        auto current = input.opposite();
        while (true) {
            BOOST_ASSERT(current); // NOLINT
            auto&& expr = current->owner();
            using kind = relation::expression_kind;
            switch (expr.kind()) {
                case kind::scan: {
                    auto&& result = unsafe_downcast<relation::scan>(expr);
                    // the scan with end-points is already rewritten,
                    // and the scan with row_slice cannot be the index side,
                    // because its row_slice will be applied for each left row instead of the whole scan
                    if (result.lower() || result.upper() || result.row_slice()) {
                        return {};
                    }
                    return result;
                }

                case kind::filter: {
                    auto&& filter = unsafe_downcast<relation::filter>(expr);
                    filters.emplace_back(std::addressof(filter));
                    current = filter.input().opposite();
                    break; // continue to upstream
                }

                default:
                    return {};
            }
        }
    }

    std::optional<candidate> estimate_candidate(
            relation::scan& scan,
            storage::index const& index,
            scan_key_collector& collector,
            join_side side,
            sequence_view<relation::filter* const> filters) const {
        auto access = estimate_index(collector, index, index_estimator_);
        if (access.terms.empty()) {
            // index based join must have at least one term
            return {};
        }
        if (access.kind != index_candidate::access_kind::find
                && !(allow_join_scan_ && access.scannable)) {
            // no accepted methods
            return {};
        }
        auto join_key = find_join_key(index, access.terms);
        return candidate {
                scan,
                side,
                std::move(access),
                { filters.begin(), filters.end() },
                join_key,
        };
    }

    /**
     * @brief returns whether the expression depends on the opposite input of the join.
     * @details The factors never refer the columns of the target scan (see search_key_term_builder),
     *      so that the stream variables in them always come from the opposite input.
     */
    static bool depends_on_opposite(scalar::expression const& factor) {
        bool found = false;
        collect_stream_variables(factor, [&](auto&&) { found = true; });
        return found;
    }

    /**
     * @brief returns whether any of the terms depends on the opposite input of the join.
     */
    static bool depends_on_opposite(sequence_view<scan_key_collector::term* const> terms) {
        for (auto* term : terms) {
            for (auto&& factor : { term->equivalent_factor(), term->lower_factor(), term->upper_factor() }) {
                if (factor && depends_on_opposite(*factor)) {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     * @brief returns the leading key column which has an equivalent condition with the opposite input of the join.
     * @details This skips the leading keys which are equivalent to constants, because they also narrow the scan
     *      before the range of the resulting column.
     * @return the key column, or empty if there is no such column
     */
    static optional_ptr<storage::column const> find_join_key(
            storage::index const& index,
            sequence_view<scan_key_collector::term* const> terms) {
        for (std::size_t i = 0, n = terms.size(); i < n; ++i) {
            auto factor = terms[i]->equivalent_factor();
            if (!factor) {
                break;
            }
            if (depends_on_opposite(*factor)) {
                return index.keys()[i].column();
            }
        }
        return {};
    }

    /**
     * @brief estimates how to read the join input first, using the index of the candidate.
     * @param target the candidate of the join input
     * @param own_collector the collector only for the conditions of the join input itself
     * @return the estimated kind
     */
    static leading_access_kind estimate_leading_access(candidate const& target, scan_key_collector& own_collector) {
        if (is_constant_row(target)) {
            return leading_access_kind::single_row;
        }
        if (target.join_key && own_collector.find_range(*target.join_key)) {
            return leading_access_kind::join_key_range;
        }
        return leading_access_kind::unknown;
    }

    /**
     * @brief returns whether the candidate is estimated to provide at most one row only by constants.
     */
    static bool is_constant_row(candidate const& target) {
        return is_single_row(target.access) && !depends_on_opposite(target.access.terms);
    }

    static relation::expression::input_port_type& input(relation::intermediate::join& expr, join_side side) {
        return side == join_side::left ? expr.left() : expr.right();
    }

    static relation::expression::input_port_type const& input(relation::intermediate::join const& expr, join_side side) {
        return side == join_side::left ? expr.left() : expr.right();
    }

    bool is_better(
            relation::intermediate::join const& expr,
            std::optional<candidate> const& saved,
            candidate const& current) const {
        if (!saved) {
            return true;
        }
        double saved_scale = 1.0;
        double current_scale = 1.0;
        // NOTE: currently flow_volume_info is always empty, so that this never weights the costs
        auto saved_vol = flow_volume_.find(input(expr, saved->side));
        auto current_vol = flow_volume_.find(input(expr, current.side));
        if (saved_vol && current_vol) {
            saved_scale = saved_vol->row_count * saved_vol->column_size;
            current_scale = current_vol->row_count * current_vol->column_size;
        }
        return compare_index_candidates(current.access, current_scale, saved->access, saved_scale, parameters_)
                == candidate_comparison::better;
    }

    /**
     * @brief rewrites the join into the index join which searches the index of the candidate.
     * @param expr the target join
     * @param target the candidate of the join input to search
     */
    void rewrite(relation::intermediate::join& expr, candidate& target) {
        auto condition = apply_result(expr, target);
        merge_filters(std::move(condition), target.filters);
    }

    expression_ref apply_result(relation::intermediate::join& expr, candidate& saved) {
        if (saved.side == join_side::left) {
            swap_upstream(expr.left(), expr.right());
        }
        auto&& source = saved.scan.get();
        auto&& access = saved.access;
        auto&& index = access.index.get();
        if (access.kind == index_candidate::access_kind::find) {
            return rewrite_as_join_find(expr, source, index, access.terms);
        }
        return rewrite_as_join_scan(expr, source, index, access.terms);
    }

    expression_ref rewrite_as_join_find(
            relation::intermediate::join& expr,
            relation::scan& source,
            storage::index const& index,
            sequence_view<scan_key_collector::term*> terms) {
        BOOST_ASSERT(terms.size() <= index.keys().size()); // NOLINT

        std::vector<relation::join_find::key> keys {};
        fill_search_key(index, keys, terms);

        binding::factory bindings {};
        auto&& result = work_graph_.emplace<relation::join_find>(
                expr.operator_kind(),
                bindings(index),
                std::move(source.columns()),
                std::move(keys),
                expr.release_condition());

        // reconnect
        BOOST_ASSERT(expr.left().opposite()); // NOLINT
        BOOST_ASSERT(expr.right().opposite()); // NOLINT
        BOOST_ASSERT(expr.output().opposite()); // NOLINT
        auto&& upstream = *expr.left().opposite();
        auto&& downstream = *expr.output().opposite();
        expr.left().disconnect_all();
        expr.right().disconnect_all();
        expr.output().disconnect_all();
        result.left().connect_to(upstream);
        result.output().connect_to(downstream);

        // NOTE: orphaned scan operator will be removed later

        return result.ownership_condition();
    }

    expression_ref rewrite_as_join_scan(
            relation::intermediate::join& expr,
            relation::scan& source,
            storage::index const& index,
            sequence_view<scan_key_collector::term*> terms) {
        BOOST_ASSERT(terms.size() <= index.keys().size()); // NOLINT

        binding::factory bindings {};
        relation::join_scan::endpoint lower {};
        relation::join_scan::endpoint upper {};

        fill_endpoints(index, lower, upper, terms);

        auto&& result = work_graph_.emplace<relation::join_scan>(
                expr.operator_kind(),
                bindings(index),
                std::move(source.columns()),
                std::move(lower),
                std::move(upper),
                expr.release_condition());

        // reconnect
        BOOST_ASSERT(expr.left().opposite()); // NOLINT
        BOOST_ASSERT(expr.right().opposite()); // NOLINT
        BOOST_ASSERT(expr.output().opposite()); // NOLINT
        auto&& upstream = *expr.left().opposite();
        auto&& downstream = *expr.output().opposite();
        expr.left().disconnect_all();
        expr.right().disconnect_all(); // make scan orphaned
        expr.output().disconnect_all();
        result.left().connect_to(upstream);
        result.output().connect_to(downstream);

        // NOTE: orphaned scan/join operator will be removed later

        return result.ownership_condition();
    }

    /*
     * NOTE: the terms used as the search keys were already removed from the join condition and the filters,
     * and they were replaced with TRUE (see search_key_term::purge_*()).
     * This merges the rest conditions of the filters into the join condition, and then makes the filters orphaned.
     * The orphaned filters (and the orphaned scan) will be removed in install().
     */
    void merge_filters(expression_ref condition, sequence_view<relation::filter*> filters) {
        std::vector<std::unique_ptr<scalar::expression>> terms {};
        terms.reserve(filters.size() + 1);
        if (auto&& current = condition.find();
                current
                && current != boolean_expression(true)) {
            terms.emplace_back(condition.exchange({}));
        }
        for (auto* filter : filters) {
            if (filter->condition() != boolean_expression(true)) {
                terms.emplace_back(filter->release_condition());
            }
            // NOTE: orphaned filter operator will be removed later
            filter->input().disconnect_all();
            filter->output().disconnect_all();
        }
        condition = make_balanced_binary(scalar::binary_operator::conditional_and, std::move(terms));
    }
};

} // namespace

// FIXME: revise

void rewrite_join(
        relation::graph_type& graph,
        analyzer::index_estimator const& index_estimator,
        index_selection_parameters const& parameters,
        flow_volume_info const& flow_volume,
        bool allow_join_scan,
        search_key_restriction const& restriction) {
    engine e { index_estimator, parameters, flow_volume, allow_join_scan, restriction };
    e.process(graph);
}

} // namespace yugawara::analyzer::details
