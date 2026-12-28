#include "never_interferes_with_reader.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include <takatori/descriptor/relation.h>
#include <takatori/descriptor/variable.h>

#include <takatori/relation/details/mapping_element.h>
#include <takatori/relation/find.h>
#include <takatori/relation/scan.h>

#include <takatori/util/downcast.h>

#include <yugawara/binding/extract.h>
#include <yugawara/storage/column.h>
#include <yugawara/storage/index.h>

namespace yugawara::analyzer::details {

namespace descriptor = ::takatori::descriptor;
namespace relation = ::takatori::relation;

using ::takatori::util::unsafe_downcast;

namespace {

using column_mapping = relation::details::mapping_element;

struct reader_info {
    storage::index const& index;
    std::vector<column_mapping> const& columns;
};

std::optional<reader_info> extract_reader(relation::expression const& expr) {
    auto extract = [](auto const& reader) -> std::optional<reader_info> {
        if (auto index = binding::extract_if<storage::index>(reader.source())) {
            return reader_info { *index, reader.columns() };
        }
        return {};
    };
    if (expr.kind() == relation::scan::tag) {
        return extract(unsafe_downcast<relation::scan>(expr));
    }
    if (expr.kind() == relation::find::tag) {
        return extract(unsafe_downcast<relation::find>(expr));
    }
    return {};
}

bool contains_key(storage::index const& index, storage::column const& column) {
    return std::any_of(index.keys().begin(), index.keys().end(), [&](auto&& key) {
        return std::addressof(key.column()) == std::addressof(column);
    });
}

// whether the writer locates the rows by the primary key columns which the reader provides
bool is_writing_provided_rows(
        reader_info const& info,
        relation::write const& writer,
        storage::index const& primary) {
    return std::all_of(primary.keys().begin(), primary.keys().end(), [&](auto&& key) {
        auto is_primary_key = [&](descriptor::variable const& column) {
            auto resolved = binding::extract_if<storage::column>(column);
            return resolved && std::addressof(*resolved) == std::addressof(key.column());
        };
        auto written = std::find_if(writer.keys().begin(), writer.keys().end(), [&](auto&& mapping) {
            return is_primary_key(mapping.destination());
        });
        if (written == writer.keys().end()) {
            return false;
        }
        return std::any_of(info.columns.begin(), info.columns.end(), [&](auto&& mapping) {
            return mapping.destination() == written->source() && is_primary_key(mapping.source());
        });
    });
}

// whether the writer does not change any columns in the primary key nor the key of the index to read
bool never_changes_keys(relation::write const& writer, storage::index const& index, storage::index const& primary) {
    return std::all_of(writer.columns().begin(), writer.columns().end(), [&](auto&& mapping) {
        auto column = binding::extract_if<storage::column>(mapping.destination());
        return column && !contains_key(index, *column) && !contains_key(primary, *column);
    });
}

} // namespace

bool never_interferes_with_reader(relation::write const& writer, relation::expression const& reader) {
    using kind = relation::write_kind;
    if (writer.operator_kind() != kind::delete_ && writer.operator_kind() != kind::update) {
        return false;
    }
    auto info = extract_reader(reader);
    // NOTE: the write operators always take the primary index as their destination
    auto primary = binding::extract_if<storage::index>(writer.destination());
    if (!info || !primary || primary->keys().empty()) {
        return false;
    }
    if (std::addressof(info->index.table()) != std::addressof(primary->table())) {
        return false;
    }
    if (!is_writing_provided_rows(*info, writer, *primary)) {
        return false;
    }
    return writer.operator_kind() == kind::delete_ || never_changes_keys(writer, info->index, *primary);
}

} // namespace yugawara::analyzer::details
