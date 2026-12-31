#include "search_key_type_checker.h"

#include <memory>
#include <utility>

#include <takatori/type/data.h>

#include <yugawara/analyzer/expression_mapping.h>
#include <yugawara/analyzer/variable_resolution.h>
#include <yugawara/type/category.h>

namespace yugawara::analyzer::details {

namespace descriptor = ::takatori::descriptor;
namespace relation = ::takatori::relation;
namespace scalar = ::takatori::scalar;

namespace {

/// @brief returns whether the analyzer could not determine the type.
bool is_unknown(std::shared_ptr<::takatori::type::data const> const& type) {
    return !type || type::category_of(*type) == type::category::unresolved;
}

} // namespace

search_key_type_checker::search_key_type_checker(search_key_restriction const& restriction) :
    restriction_ { restriction }
{}

void search_key_type_checker::resolve(relation::graph_type const& graph) {
    expression_analyzer analyzer {};
    // NOTE: we ignore the errors here, because the compiler has already validated the graph,
    // and will do it again after the optimization
    analyzer.resolve(graph, false, type_repository_);
    extract_types(analyzer);
}

void search_key_type_checker::resolve(relation::scan const& expression) {
    expression_analyzer analyzer {};
    analyzer.resolve(expression, false, false, type_repository_);
    extract_types(analyzer);
}

void search_key_type_checker::extract_types(expression_analyzer const& analyzer) {
    // NOTE: the analyzer may remember the types of variables as the references to the expressions in the graph,
    // but they will be moved or disposed by the optimization, so that we extract just their types here
    analyzer.variables().each([&](descriptor::variable const& variable, variable_resolution const& resolution) {
        if (auto type = analyzer.inspect(resolution)) {
            variables_->bind(variable, variable_resolution { std::move(type) }, true);
        }
    });
}

bool search_key_type_checker::operator()(descriptor::variable const& key, scalar::expression const& value) {
    // NOTE: the analyzer also remembers the types by the address of the expressions, so that we never reuse it
    expression_analyzer analyzer { std::make_shared<expression_mapping>(), variables_ };
    auto key_type = analyzer.inspect(key);
    if (is_unknown(key_type)) {
        return true;
    }
    auto value_type = analyzer.resolve(value, false, type_repository_);
    return is_unknown(value_type) || !restriction_(*key_type, *value_type);
}

} // namespace yugawara::analyzer::details
