#include "netchaos/infrastructure/TcCommandBuilder.hpp"

#include <cstdint>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <utility>

namespace netchaos::infrastructure {
namespace {

std::string formatDuration(std::chrono::milliseconds duration)
{
    return std::to_string(duration.count()) + "ms";
}

std::string formatLoss(const domain::PacketLoss& loss)
{
    auto text = std::to_string(loss.wholePercent);
    if (!loss.fractionalDigits.empty()) {
        text += '.';
        text += loss.fractionalDigits;
    }
    return text;
}

std::optional<TcBuildError> lossRepresentationError(const domain::PacketLoss& loss,
                                                     const std::string& decimal)
{
    if (loss.wholePercent == 0 && loss.fractionalDigits.find_first_not_of('0') == std::string::npos) {
        return std::nullopt; // Explicit zero is allowed alongside a positive delay.
    }

    std::istringstream input(decimal);
    input.imbue(std::locale::classic());
    double percent = 0;
    input >> percent;

    // iproute2 parses the decimal as a double and rounds probability * UINT32_MAX.
    // At the endpoints, exact half-way values round to the even integer (0 or max-1).
    constexpr double max = std::numeric_limits<std::uint32_t>::max();
    const double scaled = (percent / 100.0) * max;
    if (!input || scaled <= 0.5) {
        return TcBuildError::LossRoundsToZero;
    }
    if (scaled > max - 0.5) {
        return TcBuildError::LossRoundsToFull;
    }
    return std::nullopt;
}

} // namespace

ProcessCommand buildTcShow(const domain::NetworkInterface& interfaceName, bool includeHidden)
{
    ProcessCommand command{"tc", {"qdisc", "show", "dev", interfaceName}};
    if (includeHidden) {
        command.arguments.emplace_back("invisible");
    }
    return command;
}

ProcessCommand buildTcClassShow(const domain::NetworkInterface& interfaceName)
{
    return {"tc", {"class", "show", "dev", interfaceName}};
}

ProcessCommand buildTcFilterShow(const domain::NetworkInterface& interfaceName)
{
    // Without a parent selector the kernel dumps the root classifier block.
    return {"tc", {"filter", "show", "dev", interfaceName}};
}

TcBuildResult buildTcApply(const domain::NetworkInterface& interfaceName,
                           const domain::ValidatedNetworkSettings& validated,
                           ApplyMode mode)
{
    const auto& settings = validated.settings();
    const bool change = mode == ApplyMode::Change;
    ProcessCommand command{"tc", {"qdisc", change ? "change" : "add", "dev", interfaceName,
                                   "root", "handle", netChaosQdiscHandle, "netem"}};
    auto& args = command.arguments;

    // Updates supply all three effects so omitted values do not carry over.
    if (settings.delay || change) {
        args.emplace_back("delay");
        args.push_back(formatDuration(settings.delay.value_or(domain::Delay::zero())));
        if (settings.jitter || change) {
            args.push_back(formatDuration(settings.jitter.value_or(domain::Jitter::zero())));
        }
    }
    if (settings.loss || change) {
        auto percent = settings.loss ? formatLoss(*settings.loss) : std::string{"0"};
        if (settings.loss) {
            if (const auto error = lossRepresentationError(*settings.loss, percent)) {
                return *error;
            }
        }
        args.emplace_back("loss");
        args.emplace_back("random");
        percent += '%';
        args.push_back(std::move(percent));
    }
    return command;
}

ProcessCommand buildTcReset(const domain::NetworkInterface& interfaceName)
{
    return {"tc", {"qdisc", "del", "dev", interfaceName, "root", "handle", netChaosQdiscHandle, "netem"}};
}

} // namespace netchaos::infrastructure