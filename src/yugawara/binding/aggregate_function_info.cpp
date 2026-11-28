#include <yugawara/binding/aggregate_function_info.h>

#include <takatori/util/hash.h>

#include "class_id_util.h"

namespace yugawara::binding {

aggregate_function_info::aggregate_function_info(
        declaration_pointer declaration,
        std::optional<well_known_kind> well_known,
        std::optional<extremum_kind> extremum) noexcept :
    declaration_ { std::move(declaration) },
    well_known_ { well_known },
    extremum_ { extremum }
{}

std::size_t aggregate_function_info::class_id() const noexcept {
    return class_id_delegate(*this);
}

aggregate::declaration const& aggregate_function_info::declaration() const noexcept {
    return *declaration_;
}

aggregate_function_info& aggregate_function_info::declaration(declaration_pointer declaration) noexcept {
    declaration_ = std::move(declaration);
    return *this;
}

aggregate_function_info::declaration_pointer const& aggregate_function_info::shared_declaration() const noexcept {
    return declaration_;
}

std::optional<aggregate_function_info::well_known_kind> aggregate_function_info::well_known() const noexcept {
    return well_known_;
}

std::optional<aggregate_function_info::extremum_kind> aggregate_function_info::extremum() const noexcept {
    return extremum_;
}

bool operator==(aggregate_function_info const& a, aggregate_function_info const& b) noexcept {
    return a.declaration().definition_id() == b.declaration().definition_id();
}

bool operator!=(aggregate_function_info const& a, aggregate_function_info const& b) noexcept {
    return !(a == b);
}

std::ostream& operator<<(std::ostream& out, aggregate_function_info const& value) {
    out << value.declaration();
    if (auto well_known = value.well_known()) {
        out << " [well_known=" << *well_known << "]";
    }
    if (auto extremum = value.extremum()) {
        out << " [extremum=" << *extremum << "]";
    }
    return out;
}

bool aggregate_function_info::equals(::takatori::descriptor::aggregate_function::entity_type const& other) const noexcept {
    return equals_delegate(*this, other);
}

std::size_t aggregate_function_info::hash() const noexcept {
    return takatori::util::hash(declaration_->definition_id(), descriptor_type::tag);
}

std::ostream& aggregate_function_info::print_to(std::ostream& out) const {
    return out << *this;
}

aggregate_function_info::descriptor_type wrap(std::shared_ptr<aggregate_function_info> info) noexcept {
    return aggregate_function_info::descriptor_type { std::move(info) };
}

aggregate_function_info& unwrap(aggregate_function_info::descriptor_type const& descriptor) {
    return ::takatori::util::unsafe_downcast<aggregate_function_info>(descriptor.entity());
}

} // namespace yugawara::binding
