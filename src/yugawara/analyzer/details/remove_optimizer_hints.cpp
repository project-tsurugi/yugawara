#include "remove_optimizer_hints.h"

#include <takatori/relation/intermediate/join.h>

#include <takatori/util/downcast.h>

namespace yugawara::analyzer::details {

namespace relation = ::takatori::relation;

using ::takatori::util::unsafe_downcast;

void remove_optimizer_hints(relation::graph_type& graph) {
    for (auto&& expr : graph) {
        if (expr.kind() == relation::intermediate::join::tag) {
            unsafe_downcast<relation::intermediate::join>(expr).hint().reset();
        }
    }
}

} // namespace yugawara::analyzer::details
