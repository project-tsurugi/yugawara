#pragma once

#include <takatori/relation/expression.h>
#include <takatori/relation/write.h>

namespace yugawara::analyzer::details {

/**
 * @brief returns whether or not the write operator never interferes with the given operator which reads the same table.
 * @details If this returns `true`, the write operator never affects the result of the reader,
 *      even if they run together.
 *
 *      This only detects the case where the reader just provides the rows to write: each row is modified only after
 *      it has been read, and it never appears again in the succeeding rows of the reader.
 *      That is, this returns `true` only if all of the following conditions are satisfied:
 *
 *      - the write operator is `DELETE` or `UPDATE`
 *      - the reader is `scan` or `find`, on an index of the table to write
 *      - the write keys are the primary key columns of the rows which the reader provides
 *      - the write operator does not change any columns in the primary key nor the key of the index to read
 *
 *      This relies on the one-to-one correspondence between the index entries and the rows of the table
 *      (see storage::index).
 * @param writer the write operator
 * @param reader the operator which reads the table to write.
 *      The write operator must be reachable from it only through the operators in the same process
 * @return true if the write operator never interferes with the reader
 * @return false if the write operator may interfere with the reader, or it is not sure
 */
[[nodiscard]] bool never_interferes_with_reader(
        ::takatori::relation::write const& writer,
        ::takatori::relation::expression const& reader);

} // namespace yugawara::analyzer::details
