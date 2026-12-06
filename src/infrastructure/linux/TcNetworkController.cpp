#include "netchaos/infrastructure/TcNetworkController.hpp"

#include "netchaos/infrastructure/TcCommandBuilder.hpp"

#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <net/if.h>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace netchaos::infrastructure {
namespace {

using application::NetworkError;
using application::NetworkErrorKind;

constexpr char tcPath[] = "/usr/bin/tc";
constexpr char sudoPath[] = "/usr/bin/sudo";

NetworkError lossError(TcBuildError error)
{
    return {NetworkErrorKind::UnsupportedLoss, error == TcBuildError::LossRoundsToZero
        ? "positive --loss rounds to 0% in netem; choose a larger value or omit --loss"
        : "--loss rounds to 100% in netem; choose a smaller value"};
}

bool blank(std::string_view value)
{
    return value.find_first_not_of(" \t\r\n") == std::string_view::npos;
}

std::optional<double> decimalValue(std::string_view text)
{
    std::istringstream input{std::string(text)};
    input.imbue(std::locale::classic());
    double value;
    if (!(input >> value) || !input.eof() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

std::optional<double> displayValue(double value, int precision)
{
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(precision) << value;
    return decimalValue(output.str());
}

bool matchesDuration(std::string_view text, std::chrono::milliseconds requested)
{
    const auto unit = text.find_first_not_of("0123456789.");
    if (unit == std::string_view::npos) {
        return false;
    }
    const auto value = decimalValue(text.substr(0, unit));
    const auto suffix = text.substr(unit);
    const double scale = suffix == "s" ? 1000. : suffix == "ms" ? 1. : suffix == "us" ? 0.001 : 0.000001;
    const double expectedMillis = static_cast<double>(requested.count());
    // tc prints delay and jitter with three significant digits in its chosen unit.
    const auto expected = displayValue(expectedMillis / scale, 3);
    return value && expected && *value == *expected;
}

bool matchesLoss(std::string_view text, const std::optional<domain::PacketLoss>& requested)
{
    std::string decimal = "0";
    if (requested) {
        decimal = std::to_string(requested->wholePercent);
        if (!requested->fractionalDigits.empty()) {
            decimal += '.' + requested->fractionalDigits;
        }
    }
    const auto percent = decimalValue(decimal);
    const auto value = decimalValue(text.substr(0, text.size() - 1));
    if (!percent || !value) {
        return false;
    }
    // Mirror tc's uint32 quantization followed by the six significant digits of %g.
    constexpr double max = std::numeric_limits<std::uint32_t>::max();
    const double encoded = std::rint((*percent / 100.) * max);
    const auto expected = displayValue((100. * encoded) / max, 6);
    return expected && *value == *expected;
}

std::string diagnostic(std::string_view text)
{
    constexpr std::size_t maxLength = 512;
    std::string sanitized(text.substr(0, maxLength));
    for (char& ch : sanitized) {
        if (static_cast<unsigned char>(ch) < 32 || static_cast<unsigned char>(ch) == 127) {
            ch = ' ';
        }
    }
    if (text.size() > maxLength) {
        sanitized += "...";
    }
    return sanitized;
}

std::string errorText(int error)
{
    return std::error_code(error, std::generic_category()).message();
}

NetworkError processError(const ProcessResult& result, bool privileged)
{
    const auto detail = diagnostic(result.stderrText);
    if (const auto* launch = std::get_if<LaunchError>(&result.outcome)) {
        const auto tool = privileged ? "sudo" : "tc";
        return {launch->error == ENOENT ? NetworkErrorKind::ToolNotFound : NetworkErrorKind::Launch,
                std::string("could not start ") + tool + ": " + errorText(launch->error)};
    }
    if (const auto* signaled = std::get_if<Signaled>(&result.outcome)) {
        return {NetworkErrorKind::Signaled, "process terminated by signal " + std::to_string(signaled->signal) + ": " + detail};
    }
    if (const auto* error = std::get_if<RunnerError>(&result.outcome)) {
        const char* step = "prepare";
        switch (error->step) {
        case RunnerStep::Prepare: break;
        case RunnerStep::Poll: step = "poll"; break;
        case RunnerStep::Read: step = "read"; break;
        case RunnerStep::Wait: step = "wait"; break;
        }
        return {NetworkErrorKind::Runner, std::string("process runner failed at ") + step + ": " + errorText(error->error)};
    }
    const auto code = std::get<Exited>(result.outcome).code;
    const auto ending = " (exit " + std::to_string(code) + "): " + detail;
    if (privileged && detail.find("command not found") != std::string::npos) {
        return {NetworkErrorKind::ToolNotFound, "tc was not found by sudo" + ending};
    }
    if (detail.find("Operation not permitted") != std::string::npos ||
        detail.find("Permission denied") != std::string::npos ||
        (privileged && detail.find("sudo:") != std::string::npos)) {
        return {NetworkErrorKind::Permission, "insufficient permissions or sudo refused the request" + ending};
    }
    if (detail.find("Cannot find device") != std::string::npos) {
        return {NetworkErrorKind::InterfaceNotFound, "network interface not found" + ending};
    }
    return {NetworkErrorKind::CommandFailed, "tc failed" + ending};
}

bool validInterfaceArgument(std::string_view name)
{
    if (name.empty() || name.size() >= IF_NAMESIZE || name == "." || name == "..") {
        return false;
    }
    for (const unsigned char ch : name) {
        if (ch <= 32 || ch >= 127 || ch == '/' || ch == ':') {
            return false;
        }
    }
    return true;
}

} // namespace

TcNetworkController::TcNetworkController(IProcessRunner& runner)
    : TcNetworkController(runner, if_nametoindex)
{
}

TcNetworkController::TcNetworkController(IProcessRunner& runner, InterfaceIndex interfaceIndex)
    : runner_(runner), interfaceIndex_(interfaceIndex)
{
}

std::variant<std::string, NetworkError> TcNetworkController::query(const ProcessCommand& command)
{
    auto result = runner_.run(tcPath, command.arguments);
    const auto* exited = std::get_if<Exited>(&result.outcome);
    if (!exited || exited->code != 0) {
        return processError(result, false);
    }
    if (!result.stderrText.empty()) {
        return NetworkError{NetworkErrorKind::Parse, "unexpected tc diagnostic: " + diagnostic(result.stderrText)};
    }
    return std::move(result.stdoutText);
}

std::variant<unsigned int, NetworkError> TcNetworkController::resolveInterface(const domain::NetworkInterface& interfaceName)
{
    // tc copies device names into a fixed-size buffer; never let a long name target a prefix.
    if (!validInterfaceArgument(interfaceName)) {
        return NetworkError{NetworkErrorKind::InvalidInterface, "invalid Linux interface name"};
    }
    const auto index = interfaceIndex_(interfaceName.c_str());
    if (index == 0) {
        return NetworkError{NetworkErrorKind::InterfaceNotFound, "network interface not found by its exact name"};
    }
    return index;
}

SnapshotResult TcNetworkController::inspect(const domain::NetworkInterface& interfaceName, bool includeHidden)
{
    const auto device = resolveInterface(interfaceName);
    if (const auto* error = std::get_if<NetworkError>(&device)) {
        return *error;
    }
    const auto output = query(buildTcShow(interfaceName, includeHidden));
    if (const auto* error = std::get_if<NetworkError>(&output)) {
        return *error;
    }
    return parseTcQdisc(std::get<std::string>(output));
}

std::optional<NetworkError> TcNetworkController::checkDependencies(const domain::NetworkInterface& interfaceName,
                                                                    const QdiscSnapshot& snapshot)
{
    if (snapshot.hasOtherQueues) {
        return NetworkError{NetworkErrorKind::Conflict, "additional qdiscs detected; refusing to modify the interface"};
    }
    const std::array commands{buildTcClassShow(interfaceName), buildTcFilterShow(interfaceName)};
    for (const auto& command : commands) {
        auto output = query(command);
        if (auto* error = std::get_if<NetworkError>(&output)) {
            error->detail = "could not check " + command.arguments.front() + " dependencies: " + error->detail;
            return *error;
        }
        if (!blank(std::get<std::string>(output))) {
            return NetworkError{NetworkErrorKind::Conflict, "nonempty " + command.arguments.front() +
                                " listing; refusing to modify the interface"};
        }
    }
    return std::nullopt;
}

std::optional<NetworkError> TcNetworkController::modify(const ProcessCommand& command)
{
    std::vector<std::string> arguments{"-n", tcPath};
    arguments.insert(arguments.end(), command.arguments.begin(), command.arguments.end());
    const auto result = runner_.run(sudoPath, arguments);
    const auto* exited = std::get_if<Exited>(&result.outcome);
    if (!exited || exited->code != 0) {
        auto error = processError(result, true);
        const auto* runnerError = std::get_if<RunnerError>(&result.outcome);
        if ((runnerError && runnerError->step != RunnerStep::Prepare) ||
            std::holds_alternative<Signaled>(result.outcome)) {
            return NetworkError{NetworkErrorKind::Unconfirmed,
                                "write outcome unknown; inspect status before retrying: " + error.detail};
        }
        return error;
    }
    if (!blank(result.stderrText)) {
        return NetworkError{NetworkErrorKind::Unconfirmed, "tc reported a warning after the write; inspect status: " +
                            diagnostic(result.stderrText)};
    }
    return std::nullopt;
}

application::ApplyResult TcNetworkController::apply(const domain::NetworkInterface& interfaceName,
                                                    const domain::ValidatedNetworkSettings& settings)
{
    auto command = buildTcApply(interfaceName, settings, ApplyMode::Add);
    if (const auto* error = std::get_if<TcBuildError>(&command)) {
        return lossError(*error);
    }
    const auto device = resolveInterface(interfaceName);
    if (const auto* error = std::get_if<NetworkError>(&device)) {
        return *error;
    }
    const auto index = std::get<unsigned int>(device);
    const auto before = inspect(interfaceName, true);
    if (const auto* error = std::get_if<NetworkError>(&before)) {
        return *error;
    }
    const auto& snapshot = std::get<QdiscSnapshot>(before);
    const bool updated = snapshot.status.effects.has_value();
    if (!updated && snapshot.status.root && !snapshot.isDefaultRoot) {
        return NetworkError{NetworkErrorKind::Conflict, "root qdisc is neither NetChaos nor a supported kernel default"};
    }
    if (const auto error = checkDependencies(interfaceName, snapshot)) {
        return *error;
    }
    if (updated) {
        command = buildTcApply(interfaceName, settings, ApplyMode::Change);
    }
    if (const auto* error = std::get_if<TcBuildError>(&command)) {
        return lossError(*error);
    }
    if (interfaceIndex_(interfaceName.c_str()) != index) {
        return NetworkError{NetworkErrorKind::Conflict, "network interface changed during checks"};
    }
    if (const auto error = modify(std::get<ProcessCommand>(command))) {
        return *error;
    }

    const auto after = inspect(interfaceName, true);
    if (const auto* error = std::get_if<NetworkError>(&after)) {
        return NetworkError{NetworkErrorKind::Unconfirmed, "apply was not confirmed: " + error->detail};
    }
    const auto& observed = std::get<QdiscSnapshot>(after);
    if (!observed.status.effects || observed.hasOtherQueues || interfaceIndex_(interfaceName.c_str()) != index) {
        return NetworkError{NetworkErrorKind::Unconfirmed, "apply was not confirmed by the expected root netem state"};
    }
    const auto& requested = settings.settings();
    const auto& effects = *observed.status.effects;
    if (!matchesDuration(effects.delay, requested.delay.value_or(domain::Delay::zero())) ||
        !matchesDuration(effects.jitter, requested.jitter.value_or(domain::Jitter::zero())) ||
        !matchesLoss(effects.loss, requested.loss)) {
        return NetworkError{NetworkErrorKind::Unconfirmed, "observed netem effects do not match the request; inspect status"};
    }
    return application::Applied{updated, *observed.status.effects};
}

application::ResetResult TcNetworkController::reset(const domain::NetworkInterface& interfaceName)
{
    const auto device = resolveInterface(interfaceName);
    if (const auto* error = std::get_if<NetworkError>(&device)) {
        return *error;
    }
    const auto index = std::get<unsigned int>(device);
    const auto before = inspect(interfaceName, true);
    if (const auto* error = std::get_if<NetworkError>(&before)) {
        return *error;
    }
    const auto& snapshot = std::get<QdiscSnapshot>(before);
    if (!snapshot.status.effects) {
        if (snapshot.hasOtherQueues || (snapshot.status.root && !snapshot.isDefaultRoot)) {
            return NetworkError{NetworkErrorKind::Conflict, "foreign qdisc configuration; no changes made"};
        }
        return application::ResetState::AlreadyInactive;
    }
    if (const auto error = checkDependencies(interfaceName, snapshot)) {
        return *error;
    }
    if (interfaceIndex_(interfaceName.c_str()) != index) {
        return NetworkError{NetworkErrorKind::Conflict, "network interface changed during checks"};
    }
    if (const auto error = modify(buildTcReset(interfaceName))) {
        return *error; // No alternative selector or automatic retry.
    }
    const auto after = inspect(interfaceName, true);
    if (const auto* error = std::get_if<NetworkError>(&after)) {
        return NetworkError{NetworkErrorKind::Unconfirmed, "reset was not confirmed: " + error->detail};
    }
    const auto& observed = std::get<QdiscSnapshot>(after);
    if (observed.status.effects || observed.hasOtherQueues || (observed.status.root && !observed.isDefaultRoot) ||
        interfaceIndex_(interfaceName.c_str()) != index) {
        return NetworkError{NetworkErrorKind::Unconfirmed, "reset did not confirm an inactive, supported root state"};
    }
    return application::ResetState::Removed;
}

application::StatusResult TcNetworkController::status(const domain::NetworkInterface& interfaceName)
{
    auto state = inspect(interfaceName);
    if (auto* snapshot = std::get_if<QdiscSnapshot>(&state)) {
        return std::move(snapshot->status);
    }
    return std::get<NetworkError>(std::move(state));
}

} // namespace netchaos::infrastructure