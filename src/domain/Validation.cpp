#include "netchaos/domain/Validation.hpp"

#include <utility>

namespace netchaos::domain {
namespace {

bool durationOutOfRange(std::chrono::milliseconds duration)
{
    return duration < std::chrono::milliseconds::zero() || duration > std::chrono::seconds{60};
}

} // namespace

std::optional<ValidationError> validate(const NetworkSettings& settings)
{
    if (settings.delay && durationOutOfRange(*settings.delay)) {
        return ValidationError::DelayOutOfRange;
    }
    if (settings.jitter && durationOutOfRange(*settings.jitter)) {
        return ValidationError::JitterOutOfRange;
    }
    if (settings.loss && settings.loss->wholePercent >= 100) {
        return ValidationError::LossOutOfRange;
    }
    if (settings.loss && settings.loss->fractionalDigits.find_first_not_of("0123456789") != std::string::npos) {
        return ValidationError::InvalidLossDigits;
    }

    const bool positiveDelay = settings.delay && *settings.delay > Delay::zero();
    if (settings.jitter && !positiveDelay) {
        return ValidationError::JitterRequiresDelay;
    }
    const bool positiveLoss = settings.loss && (settings.loss->wholePercent > 0 ||
        settings.loss->fractionalDigits.find_first_not_of('0') != std::string::npos);
    if (!positiveDelay && !positiveLoss) {
        return ValidationError::NoPositiveEffect;
    }
    return std::nullopt;
}

ValidatedNetworkSettings::ValidatedNetworkSettings(NetworkSettings settings)
    : settings_(std::move(settings))
{
}

std::variant<ValidatedNetworkSettings, ValidationError> ValidatedNetworkSettings::from(NetworkSettings settings)
{
    if (const auto error = validate(settings)) {
        return *error;
    }
    return ValidatedNetworkSettings{std::move(settings)};
}

const NetworkSettings& ValidatedNetworkSettings::settings() const noexcept
{
    return settings_;
}

} // namespace netchaos::domain