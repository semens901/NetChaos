#pragma once

#include "netchaos/domain/NetworkSettings.hpp"

#include <optional>
#include <variant>

namespace netchaos::domain {

enum class ValidationError {
    DelayOutOfRange,
    JitterOutOfRange,
    LossOutOfRange,
    InvalidLossDigits,
    JitterRequiresDelay,
    NoPositiveEffect
};

std::optional<ValidationError> validate(const NetworkSettings& settings);

class ValidatedNetworkSettings {
public:
    static std::variant<ValidatedNetworkSettings, ValidationError> from(NetworkSettings settings);
    const NetworkSettings& settings() const noexcept;

private:
    explicit ValidatedNetworkSettings(NetworkSettings settings);

    NetworkSettings settings_;
};

} // namespace netchaos::domain