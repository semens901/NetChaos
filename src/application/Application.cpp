#include "netchaos/application/Application.hpp"

namespace netchaos::application {

ExecutionResult dispatch(const Command& command)
{
    if (const auto* apply = std::get_if<ApplyCommand>(&command)) {
        if (const auto error = domain::validate(apply->settings)) {
            return *error;
        }
        return NotImplemented{CommandKind::Apply};
    }
    if (std::holds_alternative<StatusCommand>(command)) {
        return NotImplemented{CommandKind::Status};
    }
    return NotImplemented{CommandKind::Reset};
}

} // namespace netchaos::application