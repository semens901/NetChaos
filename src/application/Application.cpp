#include "netchaos/application/Application.hpp"

#include <utility>

namespace netchaos::application {

ExecutionResult dispatch(const Command& command, INetworkController& controller)
{
    if (const auto* apply = std::get_if<ApplyCommand>(&command)) {
        const auto validated = domain::ValidatedNetworkSettings::from(apply->settings);
        if (const auto* error = std::get_if<domain::ValidationError>(&validated)) {
            return *error;
        }
        auto result = controller.apply(apply->interfaceName, std::get<domain::ValidatedNetworkSettings>(validated));
        if (auto* applied = std::get_if<Applied>(&result)) {
            return std::move(*applied);
        }
        return std::get<NetworkError>(std::move(result));
    }
    if (const auto* status = std::get_if<StatusCommand>(&command)) {
        auto result = controller.status(status->interfaceName);
        if (auto* state = std::get_if<NetworkStatus>(&result)) {
            return std::move(*state);
        }
        return std::get<NetworkError>(std::move(result));
    }
    auto result = controller.reset(std::get<ResetCommand>(command).interfaceName);
    if (const auto* state = std::get_if<ResetState>(&result)) {
        return *state;
    }
    return std::get<NetworkError>(std::move(result));
}

} // namespace netchaos::application