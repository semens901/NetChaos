#pragma once

#include "netchaos/application/Application.hpp"

#include <iosfwd>
#include <optional>
#include <string_view>

namespace netchaos::cli {

std::string_view commandName(application::CommandKind command);
void printHelp(std::ostream& out, std::optional<application::CommandKind> command);
void printHelpHint(std::ostream& out, std::optional<application::CommandKind> command);

} // namespace netchaos::cli