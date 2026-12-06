#include "netchaos/domain/Validation.hpp"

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

} // namespace netchaos::domain