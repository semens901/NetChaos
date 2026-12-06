#pragma once

#include "netchaos/application/INetworkController.hpp"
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

using ExecutionResult = std::variant<NetworkStatus, Applied, ResetState, NetworkError, domain::ValidationError>;

ExecutionResult dispatch(const Command& command, INetworkController& controller);

} // namespace netchaos::application