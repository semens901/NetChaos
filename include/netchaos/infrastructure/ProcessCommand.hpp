#pragma once

#include <string>
#include <vector>

namespace netchaos::infrastructure {

struct ProcessCommand {
    std::string executable;
    // Arguments after argv[0]; the executable is passed separately.
    std::vector<std::string> arguments;
};

} // namespace netchaos::infrastructure