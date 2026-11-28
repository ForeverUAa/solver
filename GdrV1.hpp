#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "GdrReader.hpp"

namespace align {

bool readGdrV1(std::vector<std::uint8_t> const& bytes, GdrReplay& replay,
               std::string& error);

} // namespace align
