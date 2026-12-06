#pragma once

#include <chrono>
#include <optional>
#include <string>

namespace netchaos::domain {

using NetworkInterface = std::string;
using Delay = std::chrono::milliseconds;
using Jitter = std::chrono::milliseconds;

struct PacketLoss {
    unsigned int wholePercent = 0;
    // Exact decimal digits, without the point or insignificant trailing zeros.
    std::string fractionalDigits;
};

struct NetworkSettings {
    std::optional<Delay> delay;
    std::optional<Jitter> jitter;
    std::optional<PacketLoss> loss;
};

} // namespace netchaos::domain