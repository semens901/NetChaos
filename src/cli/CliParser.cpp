#include "netchaos/cli/CliParser.hpp"

#include <array>
#include <charconv>
#include <limits>
#include <string_view>
#include <system_error>
#include <utility>

namespace netchaos::cli {
namespace {

using application::CommandKind;

bool isHelp(std::string_view argument)
{
    return argument == "--help" || argument == "-h";
}

std::optional<CommandKind> commandKind(std::string_view argument)
{
    if (argument == "apply") {
        return CommandKind::Apply;
    }
    if (argument == "status") {
        return CommandKind::Status;
    }
    if (argument == "reset") {
        return CommandKind::Reset;
    }
    return std::nullopt;
}

bool startsOption(std::string_view argument)
{
    return argument.size() > 1 && argument.front() == '-';
}

bool isDigit(char ch)
{
    return ch >= '0' && ch <= '9';
}

struct Option {
    std::string_view name;
    std::optional<std::string_view> value = std::nullopt;
};

// Both duration fields use the same syntax. The domain checks the MVP range.
std::optional<std::string> parseDuration(std::string_view value,
                                         std::optional<std::chrono::milliseconds>& duration)
{
    const auto digits = value.find_first_not_of("0123456789");
    if (digits == 0) {
        return "use a nonnegative integer followed by ms or s (e.g. 200ms)";
    }
    if (digits == std::string_view::npos) {
        return "add a duration unit: ms or s (e.g. 200ms)";
    }
    const auto unit = value.substr(digits);
    if (unit != "ms" && unit != "s") {
        if (unit.front() == '.') {
            return "use whole numbers only (e.g. 1500ms instead of 1.5s)";
        }
        return "use ms or s as the duration unit (e.g. 200ms)";
    }

    using Rep = std::chrono::milliseconds::rep;
    Rep count = 0;
    const Rep multiplier = unit == "s" ? 1000 : 1;
    const auto result = std::from_chars(value.data(), value.data() + digits, count);
    if (result.ec == std::errc::result_out_of_range ||
        count > std::numeric_limits<Rep>::max() / multiplier) {
        return "duration out of range; use 0ms to 60s";
    }
    duration = std::chrono::milliseconds{count * multiplier};
    return std::nullopt;
}

std::optional<std::string> parseLoss(std::string_view value, std::optional<domain::PacketLoss>& loss)
{
    const auto firstNonDigit = value.find_first_not_of("0123456789");
    const auto whole = value.substr(0, firstNonDigit);
    std::string_view fraction;
    if (firstNonDigit != std::string_view::npos && value[firstNonDigit] == '.') {
        fraction = value.substr(firstNonDigit + 1);
    }
    if (whole.empty() || (firstNonDigit != std::string_view::npos && fraction.empty()) ||
        fraction.find_first_not_of("0123456789") != std::string_view::npos) {
        return "use digits with an optional decimal point and fractional digits, without % (e.g. 0.5)";
    }

    unsigned int percent = 0;
    const auto result = std::from_chars(whole.data(), whole.data() + whole.size(), percent);
    if (result.ec == std::errc::result_out_of_range) {
        return "percentage out of range; use 0 <= loss < 100";
    }
    const auto lastNonZero = fraction.find_last_not_of('0');
    fraction = lastNonZero == std::string_view::npos ? std::string_view{} : fraction.substr(0, lastNonZero + 1);
    loss = domain::PacketLoss{percent, std::string(fraction)};
    return std::nullopt;
}

ParseResult parseCommand(CommandKind command, int argc, const char* const argv[])
{
    Option interfaceOption{"--interface"};
    Option delay{"--delay"};
    Option jitter{"--jitter"};
    Option loss{"--loss"};
    const std::array options{&interfaceOption, &delay, &jitter, &loss};

    for (int index = 2; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (isHelp(argument)) {
            return UsageError{"use --help or -h on its own after the command", command};
        }
        if (!startsOption(argument)) {
            return UsageError{"unexpected positional argument: '" + std::string(argument) + "'", command};
        }

        const auto equals = argument.find('=');
        const auto name = argument.substr(0, equals);
        Option* option = nullptr;
        for (auto* candidate : options) {
            if (candidate->name == name) {
                option = candidate;
                break;
            }
        }
        if (!option) {
            return UsageError{"unknown option: '" + std::string(name) + "'", command};
        }
        if (option != &interfaceOption && command != CommandKind::Apply) {
            return UsageError{std::string(name) + " is only supported by apply", command};
        }
        if (option->value) {
            return UsageError{std::string(name) + " must not be repeated", command};
        }

        if (equals != std::string_view::npos) {
            option->value = argument.substr(equals + 1);
        } else {
            if (index + 1 == argc) {
                return UsageError{"missing value for " + std::string(name), command};
            }
            const std::string_view next = argv[index + 1];
            // Let the numeric parsers diagnose negative values, not missing arguments.
            const bool negativeNumber = option != &interfaceOption && next.size() > 1 &&
                next.front() == '-' && (isDigit(next[1]) || next[1] == '.');
            if (startsOption(next) && !negativeNumber) {
                return UsageError{"missing value for " + std::string(name), command};
            }
            option->value = next;
            ++index;
        }
        if (option->value->empty()) {
            return UsageError{std::string(name) + " must not be empty", command};
        }
    }

    if (!interfaceOption.value) {
        return UsageError{"specify the required --interface option", command};
    }
    std::string interfaceName(*interfaceOption.value);
    if (command == CommandKind::Status) {
        return application::Command{application::StatusCommand{std::move(interfaceName)}};
    }
    if (command == CommandKind::Reset) {
        return application::Command{application::ResetCommand{std::move(interfaceName)}};
    }

    domain::NetworkSettings settings;
    if (delay.value) {
        if (const auto error = parseDuration(*delay.value, settings.delay)) {
            return UsageError{"--delay: " + *error, command};
        }
    }
    if (jitter.value) {
        if (const auto error = parseDuration(*jitter.value, settings.jitter)) {
            return UsageError{"--jitter: " + *error, command};
        }
    }
    if (loss.value) {
        if (const auto error = parseLoss(*loss.value, settings.loss)) {
            return UsageError{"--loss: " + *error, command};
        }
    }
    return application::Command{application::ApplyCommand{std::move(interfaceName), std::move(settings)}};
}

} // namespace

ParseResult parse(int argc, const char* const argv[])
{
    if (argc < 2) {
        return UsageError{"specify a command: apply, status or reset", std::nullopt};
    }
    const std::string_view first = argv[1];
    if (isHelp(first)) {
        if (argc != 2) {
            return UsageError{"use --help or -h on its own for general help", std::nullopt};
        }
        return HelpRequest{std::nullopt};
    }
    const auto command = commandKind(first);
    if (!command) {
        return UsageError{"unknown command: '" + std::string(first) + "'", std::nullopt};
    }
    if (argc == 3 && isHelp(argv[2])) {
        return HelpRequest{command};
    }
    return parseCommand(*command, argc, argv);
}

} // namespace netchaos::cli