#pragma once

#include "netchaos/domain/NetworkSettings.hpp"

#include <optional>

namespace netchaos::domain {

enum class ValidationError {
    DelayOutOfRange,
    JitterOutOfRange,
    LossOutOfRange,
    JitterRequiresDelay,
    NoPositiveEffect
};

std::optional<ValidationError> validate(const NetworkSettings& settings);

} // namespace netchaos::domain