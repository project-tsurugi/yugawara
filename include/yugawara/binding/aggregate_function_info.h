#pragma once

#include <cstdlib>
#include <memory>
#include <optional>
#include <ostream>
#include <string_view>

#include <takatori/descriptor/aggregate_function.h>
#include <takatori/util/object.h>

#include <yugawara/aggregate/declaration.h>

namespace yugawara::binding {

/**
 * @brief refers existing aggregate function declaration.
 */
class aggregate_function_info : public ::takatori::descriptor::aggregate_function::entity_type {
public:
    /// @brief the corresponded descriptor type.
    using descriptor_type = ::takatori::descriptor::aggregate_function;

    /// @brief the pointer type of function declaration.
    using declaration_pointer = std::shared_ptr<aggregate::declaration const>;

    /**
     * @brief represents the well-known aggregate functions.
     * @details The SQL front-end sets this when it recognizes the function call as a well-known function
     *      (e.g. by its syntax), so that the optimizer can rely on the semantics of the function without
     *      knowing the function names.
     *      The values are compared in the order of their type, which is same as the order of the index keys,
     *      and nulls are excluded.
     *      This is never observable from outside of the compiler: it is ignored in the comparison of
     *      aggregate_function_info, and it never appears in the serialized plans.
     */
    enum class well_known_kind {
        /// @brief `MIN` with one argument, which returns the smallest non-null value, or `NULL` if there is no such value.
        min,

        /// @brief `MAX` with one argument, which returns the largest non-null value, or `NULL` if there is no such value.
        max,
    };

    /**
     * @brief represents the optimization hint that the function call is a candidate of the MIN/MAX optimization.
     * @details The hint tells that the function call has exactly one argument, and its result is the value of
     *      the argument in the first input row, where the input rows are ordered by the argument
     *      (ascending for `minimum`, descending for `maximum`), or `NULL` if there are no input rows.
     *      Note that, nulls are treated as the smallest values in the order.
     *
     *      The optimizer may use this hint to read only the first row of an ordered input.
     *      This hint is never observable from outside of the optimizer: it is ignored in the comparison of
     *      aggregate_function_info, and it never appears in the serialized plans.
     */
    enum class extremum_kind {
        /// @brief the result is the argument of the first input row in ascending order.
        minimum,

        /// @brief the result is the argument of the first input row in descending order.
        maximum,
    };

    /**
     * @brief creates a new instance.
     * @param declaration the function declaration
     * @param well_known the kind of the well-known function, or empty if it is not well-known
     * @param extremum the optimization hint of the MIN/MAX optimization, or empty if it is not a candidate
     */
    explicit aggregate_function_info(
            declaration_pointer declaration,
            std::optional<well_known_kind> well_known = {},
            std::optional<extremum_kind> extremum = {}) noexcept;

    ~aggregate_function_info() override = default;
    aggregate_function_info(aggregate_function_info const& other) = delete;
    aggregate_function_info& operator=(aggregate_function_info const& other) = delete;
    aggregate_function_info(aggregate_function_info&& other) noexcept = delete;
    aggregate_function_info& operator=(aggregate_function_info&& other) noexcept = delete;

    /**
     * @brief returns the class ID.
     * @return the class ID
     */
    [[nodiscard]] std::size_t class_id() const noexcept final;

    /**
     * @brief returns the target function declaration.
     * @return the function declaration
     */
    [[nodiscard]] aggregate::declaration const& declaration() const noexcept;

    /**
     * @brief sets the target function declaration.
     * @details This never changes the well-known kind (see well_known()).
     * @param declaration the target declaration
     * @return this
     */
    aggregate_function_info& declaration(declaration_pointer declaration) noexcept;

    /**
     * @brief returns the target function declaration as shared pointer.
     * @return the function declaration as shared pointer
     */
    [[nodiscard]] declaration_pointer const& shared_declaration() const noexcept;

    /**
     * @brief returns the kind of the well-known function.
     * @return the kind
     * @return empty if the function is not well-known
     * @see well_known_kind
     */
    [[nodiscard]] std::optional<well_known_kind> well_known() const noexcept;

    /**
     * @brief returns the optimization hint of the MIN/MAX optimization.
     * @return the hint
     * @return empty if the function call is not a candidate of the optimization
     * @see extremum_kind
     */
    [[nodiscard]] std::optional<extremum_kind> extremum() const noexcept;

    /**
     * @brief returns whether or not the two functions are equivalent.
     * @details This only compares the function declarations (see well_known() and extremum()).
     * @param a the first function
     * @param b the second function
     * @return true if a == b
     * @return false otherwise
     */
    friend bool operator==(aggregate_function_info const& a, aggregate_function_info const& b) noexcept;

    /**
     * @brief returns whether or not the two functions are different.
     * @param a the first function
     * @param b the second function
     * @return true if a != b
     * @return false otherwise
     */
    friend bool operator!=(aggregate_function_info const& a, aggregate_function_info const& b) noexcept;

    /**
     * @brief appends string representation of the given value.
     * @param out the target output
     * @param value the target value
     * @return the output stream
     */
    friend std::ostream& operator<<(std::ostream& out, aggregate_function_info const& value);
    
protected:
    /**
     * @brief returns whether or not this object is equivalent to the target one.
     * @param other the target object
     * @return true if the both are equivalent
     * @return false otherwise
     */
    [[nodiscard]] bool equals(::takatori::descriptor::aggregate_function::entity_type const& other) const noexcept override;

    /**
     * @brief returns a hash code of this object.
     * @return the computed hash code
     */
    [[nodiscard]] std::size_t hash() const noexcept override;

    /**
     * @brief appends string representation of this object into the given output.
     * @param out the target output
     * @return the output
     */
    std::ostream& print_to(std::ostream& out) const override;

private:
    declaration_pointer declaration_;
    std::optional<well_known_kind> well_known_;
    std::optional<extremum_kind> extremum_;
};

/**
 * @brief returns string representation of the value.
 * @param value the target value
 * @return the corresponded string representation
 */
[[nodiscard]] constexpr std::string_view to_string_view(aggregate_function_info::well_known_kind value) noexcept {
    using namespace std::string_view_literals;
    using kind = aggregate_function_info::well_known_kind;
    switch (value) {
        case kind::min: return "min"sv;
        case kind::max: return "max"sv;
    }
    std::abort();
}

/**
 * @brief appends string representation of the given value.
 * @param out the target output
 * @param value the target value
 * @return the output
 */
inline std::ostream& operator<<(std::ostream& out, aggregate_function_info::well_known_kind value) {
    return out << to_string_view(value);
}

/**
 * @brief returns string representation of the value.
 * @param value the target value
 * @return the corresponded string representation
 */
[[nodiscard]] constexpr std::string_view to_string_view(aggregate_function_info::extremum_kind value) noexcept {
    using namespace std::string_view_literals;
    using kind = aggregate_function_info::extremum_kind;
    switch (value) {
        case kind::minimum: return "minimum"sv;
        case kind::maximum: return "maximum"sv;
    }
    std::abort();
}

/**
 * @brief appends string representation of the given value.
 * @param out the target output
 * @param value the target value
 * @return the output
 */
inline std::ostream& operator<<(std::ostream& out, aggregate_function_info::extremum_kind value) {
    return out << to_string_view(value);
}

/**
 * @brief wraps information as a descriptor.
 * @param info the source information
 * @return the wrapped descriptor
 */
[[nodiscard]] aggregate_function_info::descriptor_type wrap(std::shared_ptr<aggregate_function_info> info) noexcept;

/**
 * @brief extracts information from the descriptor.
 * @param descriptor the target descriptor
 * @return the corresponded object information
 * @warning undefined behavior if the descriptor was broken
 */
[[nodiscard]] aggregate_function_info& unwrap(aggregate_function_info::descriptor_type const& descriptor);

} // namespace yugawara::binding

/**
 * @brief std::hash specialization for yugawara::binding::aggregate_function_info.
 */
template<>
struct std::hash<yugawara::binding::aggregate_function_info> : public std::hash<::takatori::descriptor::aggregate_function::entity_type> {};
