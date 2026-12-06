#pragma once

#include "netchaos/application/INetworkController.hpp"
#include "netchaos/infrastructure/IProcessRunner.hpp"
#include "netchaos/infrastructure/ProcessCommand.hpp"
#include "netchaos/infrastructure/TcStatusParser.hpp"

namespace netchaos::infrastructure {

class TcNetworkController final : public application::INetworkController {
public:
    using InterfaceIndex = unsigned int (*)(const char*);

    explicit TcNetworkController(IProcessRunner& runner);
    TcNetworkController(IProcessRunner& runner, InterfaceIndex interfaceIndex);
    application::StatusResult status(const domain::NetworkInterface& interfaceName) override;
    application::ApplyResult apply(const domain::NetworkInterface& interfaceName,
                                   const domain::ValidatedNetworkSettings& settings) override;
    application::ResetResult reset(const domain::NetworkInterface& interfaceName) override;

private:
    SnapshotResult inspect(const domain::NetworkInterface& interfaceName, bool includeHidden = false);
    std::variant<unsigned int, application::NetworkError> resolveInterface(const domain::NetworkInterface& interfaceName);
    std::optional<application::NetworkError> checkDependencies(const domain::NetworkInterface& interfaceName,
                                                               const QdiscSnapshot& snapshot);
    std::optional<application::NetworkError> modify(const ProcessCommand& command);
    std::variant<std::string, application::NetworkError> query(const ProcessCommand& command);

    IProcessRunner& runner_;
    InterfaceIndex interfaceIndex_;
};

} // namespace netchaos::infrastructure