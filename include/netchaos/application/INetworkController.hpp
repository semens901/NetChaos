#pragma once

#include "netchaos/domain/Validation.hpp"

#include <optional>
#include <string>
#include <variant>

namespace netchaos::application {

struct QdiscIdentity {
    std::string kind;
    std::string handle;
};

struct ObservedEffects {
    // These are display values reported by tc, not the original CLI inputs.
    std::string delay = "0ms";
    std::string jitter = "0ms";
    std::string loss = "0%";
};

struct NetworkStatus {
    std::optional<QdiscIdentity> root;
    std::optional<ObservedEffects> effects;
};

enum class NetworkErrorKind {
    InvalidInterface, InterfaceNotFound, ToolNotFound, Launch, Runner, Permission,
    CommandFailed, Signaled, Parse, Conflict, UnsupportedLoss, Unconfirmed
};

struct NetworkError {
    NetworkErrorKind kind;
    std::string detail;
};

using StatusResult = std::variant<NetworkStatus, NetworkError>;

struct Applied {
    bool updated;
    ObservedEffects effects;
};

using ApplyResult = std::variant<Applied, NetworkError>;

enum class ResetState { Removed, AlreadyInactive };
using ResetResult = std::variant<ResetState, NetworkError>;

class INetworkController {
public:
    virtual ~INetworkController() = default;
    virtual StatusResult status(const domain::NetworkInterface& interfaceName) = 0;
    virtual ApplyResult apply(const domain::NetworkInterface& interfaceName,
                              const domain::ValidatedNetworkSettings& settings) = 0;
    virtual ResetResult reset(const domain::NetworkInterface& interfaceName) = 0;
};

} // namespace netchaos::application