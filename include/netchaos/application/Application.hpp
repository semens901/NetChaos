#pragma once

#include "netchaos/domain/NetworkSettings.hpp"
#include "netchaos/domain/Validation.hpp"

#include <variant>

namespace netchaos::application {

enum class CommandKind { Apply, Status, Reset };

struct ApplyCommand {
    domain::NetworkInterface interfaceName;
    domain::NetworkSettings settings;
};

struct StatusCommand {
    domain::NetworkInterface interfaceName;
};

struct ResetCommand {
    domain::NetworkInterface interfaceName;
};

using Command = std::variant<ApplyCommand, StatusCommand, ResetCommand>;

struct NotImplemented {
    CommandKind command;
};

using ExecutionResult = std::variant<NotImplemented, domain::ValidationError>;

ExecutionResult dispatch(const Command& command);

} // namespace netchaos::application