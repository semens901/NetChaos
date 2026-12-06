#pragma once

#include "netchaos/application/Application.hpp"

#include <optional>
#include <string>
#include <variant>

namespace netchaos::cli {

struct HelpRequest {
    std::optional<application::CommandKind> command;
};

struct UsageError {
    std::string message;
    std::optional<application::CommandKind> command;
};

using ParseResult = std::variant<application::Command, HelpRequest, UsageError>;

// argv includes the program name. The result owns any data it retains.
ParseResult parse(int argc, const char* const argv[]);

} // namespace netchaos::cli