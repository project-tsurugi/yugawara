#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

#include <takatori/type/primitive.h>

#include <takatori/value/primitive.h>

#include <takatori/scalar/immediate.h>
#include <takatori/scalar/variable_reference.h>
#include <takatori/scalar/unary.h>
#include <takatori/scalar/binary.h>
#include <takatori/scalar/compare.h>

#include <takatori/relation/expression.h>
#include <takatori/relation/graph.h>
#include <takatori/relation/step/take_flat.h>
#include <takatori/relation/step/take_group.h>
#include <takatori/relation/step/take_cogroup.h>
#include <takatori/relation/step/offer.h>
#include <takatori/relation/step/flatten.h>

#include <takatori/plan/graph.h>
#include <takatori/plan/process.h>
#include <takatori/plan/exchange.h>

#include <takatori/util/downcast.h>
#include <takatori/util/string_builder.h>

#include <takatori/serializer/json_printer.h>

#include <yugawara/binding/factory.h>
#include <yugawara/binding/extract.h>

#include <yugawara/serializer/object_scanner.h>

namespace yugawara::testing {

namespace t = ::takatori::type;
namespace v = ::takatori::value;
namespace descriptor = ::takatori::descriptor;
namespace scalar = ::takatori::scalar;
namespace relation = ::takatori::relation;
namespace plan = ::takatori::plan;

using ::takatori::relation::step::take_flat;
using ::takatori::relation::step::take_group;
using ::takatori::relation::step::take_cogroup;
using ::takatori::relation::step::offer;
using ::takatori::relation::step::flatten;

using ::takatori::util::downcast;
using ::takatori::util::string_builder;

using varref = scalar::variable_reference;

inline scalar::immediate constant(v::int4::entity_type value = 0) {
    return scalar::immediate {
            v::int4 { value },
            t::int4  {},
    };
}

inline scalar::immediate boolean(v::boolean::entity_type value) {
    return scalar::immediate {
            v::boolean { value },
            t::boolean {},
    };
}

inline scalar::immediate unknown(v::unknown_kind value = v::unknown_kind::null) {
    return scalar::immediate {
            v::unknown { value },
            t::unknown {},
    };
}

inline scalar::unary lnot(scalar::expression&& a) {
    return scalar::unary {
            scalar::unary_operator::conditional_not,
            std::move(a),
    };
}

inline scalar::binary land(
        scalar::expression&& a,
        scalar::expression&& b) {
    return scalar::binary {
            scalar::binary_operator::conditional_and,
            std::move(a),
            std::move(b),
    };
}

inline scalar::binary lor(
        scalar::expression&& a,
        scalar::expression&& b) {
    return scalar::binary {
        scalar::binary_operator::conditional_or,
        std::move(a),
        std::move(b),
};
}

inline scalar::compare compare(
        scalar::expression&& a,
        scalar::expression&& b,
        scalar::comparison_operator op = scalar::comparison_operator::equal) {
    return scalar::compare {
            op,
            std::move(a),
            std::move(b),
    };
}

inline scalar::compare compare(
        descriptor::variable a,
        descriptor::variable b,
        scalar::comparison_operator op = scalar::comparison_operator::equal) {
    return scalar::compare {
            op,
            varref { std::move(a) },
            varref { std::move(b) },
    };
}

template<class T, class Port>
inline T& next(Port& port) {
    if (!port.opposite()) {
        throw std::domain_error("not connected");
    }
    auto&& r = port.opposite()->owner();
    if (r.kind() != T::tag) {
        throw std::domain_error(string_builder {}
                << r.kind()
                << " <=> "
                << T::tag
                << string_builder::to_string);
    }
    return downcast<T>(r);
}

template<class T>
inline T& head(relation::graph_type& graph) {
    T* result = nullptr;
    relation::enumerate_top(graph, [&](relation::expression& v) {
        result = downcast<T>(&v);
    });
    if (result != nullptr) {
        return *result;
    }
    throw std::domain_error(string_builder {}
            << "missing head: "
            << T::tag
            << string_builder::to_string);
}

template<class T>
inline std::enable_if_t<std::is_base_of_v<plan::exchange, T>, T const&>
resolve(descriptor::relation const& desc) {
    auto&& decl = binding::extract<plan::exchange>(desc);
    if (decl.kind() != T::tag) {
        throw std::domain_error(string_builder {}
                << decl.kind()
                << " <=> "
                << T::tag
                << string_builder::to_string);
    }
    return downcast<T>(decl);
}

inline plan::process& find(plan::graph_type& g, relation::expression const& e) {
    for (auto&& s : g) {
        if (s.kind() == plan::step_kind::process) {
            auto&& p = downcast<plan::process>(s);
            if (p.operators().contains(e)) {
                return p;
            }
        }
    }
    throw std::domain_error(string_builder {}
            << "missing process that contain: "
            << e
            << string_builder::to_string);
}

inline plan::process& find(plan::graph_type& g, std::function<bool(relation::expression const&)> const& predicate) {
    for (auto&& s : g) {
        if (s.kind() == plan::step_kind::process) {
            auto&& p = downcast<plan::process>(s);
            for (auto&& expr : p.operators()) {
                if (predicate(expr)) {
                    return p;
                }
            }
        }
    }
    throw std::domain_error("missing process that contain given predicate");
}

template<class T>
std::vector<T> empty() {
    return std::vector<T>{};
}

template<class T>
void dump(T const& object, std::ostream& out) {
    ::takatori::serializer::json_printer printer { out };
    ::yugawara::serializer::object_scanner scanner {
        std::make_shared<analyzer::variable_mapping>(),
        std::make_shared<analyzer::expression_mapping>(),
    };
    scanner(object, printer);
}

/**
 * @brief returns a deep left-leaning chain of the binary operator: ((leaf OP leaf) OP leaf) OP ...
 * @param op the binary operator
 * @param depth the number of the binary operators
 * @param leaf the factory of the leaves
 * @return the chain
 * @see destroy_chain()
 */
inline std::unique_ptr<scalar::expression> deep_chain(
        scalar::binary_operator op,
        std::size_t depth,
        std::function<std::unique_ptr<scalar::expression>()> const& leaf) {
    std::unique_ptr<scalar::expression> result = leaf();
    for (std::size_t i = 0; i < depth; ++i) {
        result = std::make_unique<scalar::binary>(op, std::move(result), leaf());
    }
    return result;
}

/**
 * @brief destroys the chain created by deep_chain(), without deep recursion.
 * @param chain the chain
 */
inline void destroy_chain(std::unique_ptr<scalar::expression> chain) {
    while (chain && chain->kind() == scalar::binary::tag) {
        chain = ::takatori::util::unsafe_downcast<scalar::binary>(*chain).release_left();
    }
}

/// @private
inline void connected_terms(
        scalar::expression const& expr,
        scalar::binary_operator op,
        std::vector<scalar::expression const*>& results) {
    if (expr.kind() == scalar::binary::tag) {
        auto&& binary = downcast<scalar::binary>(expr);
        if (binary.operator_kind() == op) {
            connected_terms(binary.left(), op, results);
            connected_terms(binary.right(), op, results);
            return;
        }
    }
    results.emplace_back(std::addressof(expr));
}

/**
 * @brief returns the terms connected by the binary operator, from left to right.
 * @param expr the target expression
 * @param op the binary operator
 * @return the terms, or only the expression itself if it is not connected by the operator
 */
inline std::vector<scalar::expression const*> connected_terms(
        scalar::expression const& expr,
        scalar::binary_operator op) {
    std::vector<scalar::expression const*> results {};
    connected_terms(expr, op, results);
    return results;
}

/**
 * @brief returns the maximum number of the levels of the binary operator over the terms connected by it.
 * @param expr the target expression
 * @param op the binary operator
 * @return the number of levels, or 0 if the expression is not connected by the operator
 * @see connected_terms()
 */
inline std::size_t depth_of(scalar::expression const& expr, scalar::binary_operator op) {
    if (expr.kind() == scalar::binary::tag) {
        auto&& binary = downcast<scalar::binary>(expr);
        if (binary.operator_kind() == op) {
            return 1 + std::max(depth_of(binary.left(), op), depth_of(binary.right(), op));
        }
    }
    return 0;
}

} // namespace yugawara::testing
