#include "scan_key_collector.h"

#include <utility>

#include <takatori/relation/intermediate/dispatch.h>

#include <takatori/util/exception.h>
#include <takatori/util/string_builder.h>

#include <yugawara/binding/extract.h>

#include <yugawara/storage/index.h>
#include <yugawara/storage/column.h>

namespace yugawara::analyzer::details {

namespace descriptor = ::takatori::descriptor;
namespace scalar = ::takatori::scalar;
namespace relation = ::takatori::relation;

using ::takatori::util::ownership_reference;
using ::takatori::util::optional_ptr;
using ::takatori::util::sequence_view;
using ::takatori::util::string_builder;
using ::takatori::util::throw_exception;

using expression_ref = ownership_reference<scalar::expression>;

namespace {

storage::column const* extract_column(descriptor::variable const& variable, bool mandatory = true) {
    if (auto column = binding::extract_if<storage::column>(variable)) {
        return column.get();
    }
    if (mandatory) {
        throw_exception(std::domain_error(string_builder {}
                << "must be table columns: "
                << variable
                << string_builder::to_string));
    }
    return nullptr;
}

class factor_collector {
public:
    using output_port_type = relation::expression::output_port_type;

    explicit factor_collector(
            search_key_term_builder& builder,
            bool include_join) noexcept :
        builder_ { builder },
        for_join_ { include_join }
    {}

    void process(output_port_type& output) {
        optional_ptr current { output };
        while (current) {
            if (!current->opposite()) {
                throw_exception(std::domain_error(string_builder {}
                        << "disconnected output: "
                        << *current
                        << string_builder::to_string));
            }
            auto&& opposite = *current->opposite();
            current = relation::intermediate::dispatch(*this, opposite.owner());
        }
    }

    constexpr optional_ptr<output_port_type> operator()(relation::expression const&) noexcept {
        return {};
    }

    optional_ptr<output_port_type> operator()(relation::filter& expr) {
        builder_.add_predicate(expr.ownership_condition());
        return expr.output();
    }

    optional_ptr<output_port_type> operator()(relation::intermediate::join& expr) {
        if (!for_join_) {
            return {};
        }
        if (expr.condition()) {
            builder_.add_predicate(expr.ownership_condition());
            found_join_ = true;
        }
        return {};
    }

    [[nodiscard]] bool reach_join() const noexcept {
        return found_join_;
    }

private:
    search_key_term_builder& builder_;
    bool for_join_;
    bool found_join_ { false };
};

} // namespace

scan_key_collector::scan_key_collector(optional_ptr<search_key_type_checker> type_checker) noexcept :
    term_builder_ { std::move(type_checker) }
{}

bool scan_key_collector::operator()(relation::scan& expression, scope target) {
    clear();
    bool include_join = target == scope::join;

    // must not have any endpoint settings
    if (expression.lower() || expression.upper() || expression.row_slice()) {
        return false;
    }

    auto&& columns = expression.columns();
    term_builder_.reserve_keys(columns.size());
    referring_.reserve(columns.size());
    column_map_.reserve(columns.size());

    // create column info
    for (auto&& mapping : columns) {
        term_builder_.add_key(mapping.destination());

        auto&& column = extract_column(mapping.source());
        column_map_.emplace(column, mapping.destination());
        referring_.emplace_back(std::ref(*column));
    }

    // collect factors
    factor_collector collector { term_builder_, include_join };
    collector.process(expression.output());
    if (term_builder_.empty() || (include_join && !collector.reach_join())) {
        return false;
    }

    // set table info
    auto&& index = binding::extract<storage::index>(expression.source());
    table_.reset(index.table());

    return true;
}

void scan_key_collector::clear() {
    table_ = {};
    term_builder_.clear();
    column_map_.clear();
    referring_.clear();
}

storage::table const& scan_key_collector::table() const {
    return *table_;
}

takatori::util::optional_ptr<scan_key_collector::term> scan_key_collector::find(storage::column const& column) {
    if (auto it = column_map_.find(std::addressof(column)); it != column_map_.end()) {
        return term_builder_.find(it->second);
    }
    return {};
}

takatori::util::optional_ptr<scan_key_collector::term> scan_key_collector::find_range(storage::column const& column) {
    if (auto it = column_map_.find(std::addressof(column)); it != column_map_.end()) {
        return term_builder_.find_range(it->second);
    }
    return {};
}

sequence_view<scan_key_collector::column_ref const> scan_key_collector::referring() const {
    return referring_;
}

} // namespace yugawara::analyzer::details
