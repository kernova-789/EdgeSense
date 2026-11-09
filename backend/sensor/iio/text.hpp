#pragma once

#include "domain/types.hpp"

namespace edgesense {
Result<std::string> read_attribute(const std::filesystem::path &path);
Result<std::int64_t> parse_integer(const std::string &text);
Result<double> parse_decimal(const std::string &text);
} // namespace edgesense
