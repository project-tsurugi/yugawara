#pragma once

#include <stdexcept>
#include <string>

#include <takatori/document/region.h>

namespace yugawara::analyzer::details {

/**
 * @brief an exception which occurs when the query exceeds the limits of its size.
 * @details This is only for the internal use: compiler::operator() converts it into
 *      compiler_code::exceed_query_size_limit.
 */
class query_size_limit_error : public std::runtime_error {
public:
    /**
     * @brief creates a new instance.
     * @param message the error message
     * @param region the location where the error occurred
     */
    explicit query_size_limit_error(std::string const& message, ::takatori::document::region region = {}) :
        std::runtime_error { message },
        region_ { region }
    {}

    /**
     * @brief returns the location where the error occurred.
     * @return the location, or empty if it is not sure
     */
    [[nodiscard]] ::takatori::document::region const& region() const noexcept {
        return region_;
    }

private:
    ::takatori::document::region region_;
};

} // namespace yugawara::analyzer::details
