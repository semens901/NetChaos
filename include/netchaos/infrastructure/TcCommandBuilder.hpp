#pragma once

#include "netchaos/domain/Validation.hpp"
#include "netchaos/infrastructure/ProcessCommand.hpp"

#include <variant>

namespace netchaos::infrastructure {

inline constexpr char netChaosQdiscHandle[] = "1a:";

enum class ApplyMode { Add, Change };
enum class TcBuildError { LossRoundsToZero, LossRoundsToFull };

using TcBuildResult = std::variant<ProcessCommand, TcBuildError>;

// These functions only form argv. The caller must enforce interface and ownership checks.
ProcessCommand buildTcShow(const domain::NetworkInterface& interfaceName, bool includeHidden = false);
ProcessCommand buildTcClassShow(const domain::NetworkInterface& interfaceName);
ProcessCommand buildTcFilterShow(const domain::NetworkInterface& interfaceName);
TcBuildResult buildTcApply(const domain::NetworkInterface& interfaceName,
                           const domain::ValidatedNetworkSettings& settings,
                           ApplyMode mode);
ProcessCommand buildTcReset(const domain::NetworkInterface& interfaceName);

} // namespace netchaos::infrastructure