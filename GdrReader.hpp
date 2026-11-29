#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace align {

struct GdrInput {
    std::uint32_t frame = 0;
    std::uint8_t button = 1;
    bool player2 = false;
    bool down = false;
};

struct GdrReplay {
    double framerate = 240.0;
    std::string author;
    std::string levelName;
    std::string botName;
    std::vector<GdrInput> inputs;
};

bool readGdr2File(std::string const& path, GdrReplay& replay, std::string& error);
bool readGdrFile(std::string const& path, GdrReplay& replay, std::string& error);

} // namespace align
