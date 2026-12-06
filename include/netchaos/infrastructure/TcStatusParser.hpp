#pragma once

#include "netchaos/application/INetworkController.hpp"

#include <string_view>

namespace netchaos::infrastructure {

struct QdiscSnapshot {
    application::NetworkStatus status;
    bool hasOtherQueues = false;
    bool isDefaultRoot = false;
};

using SnapshotResult = std::variant<QdiscSnapshot, application::NetworkError>;
SnapshotResult parseTcQdisc(std::string_view output);

} // namespace netchaos::infrastructure