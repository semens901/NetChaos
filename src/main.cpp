#include "netchaos/application/Application.hpp"
#include "netchaos/cli/CliParser.hpp"
#include "netchaos/cli/HelpFormatter.hpp"
#include "netchaos/infrastructure/TcNetworkController.hpp"

#include <iostream>

namespace {

constexpr int helpExitCode = 0;
constexpr int operationErrorExitCode = 1;
constexpr int usageExitCode = 2;

void printInterface(std::ostream& out, const std::string& name)
{
    for (const unsigned char ch : name) {
        out << (ch >= 32 && ch < 127 ? static_cast<char>(ch) : '?');
    }
}

void printEffects(const netchaos::application::ObservedEffects& effects)
{
    std::cout << "  delay: " << effects.delay << "\n  jitter: " << effects.jitter
              << "\n  loss: " << effects.loss << '\n';
}

const char* validationMessage(netchaos::domain::ValidationError error)
{
    using netchaos::domain::ValidationError;
    switch (error) {
    case ValidationError::DelayOutOfRange:
        return "--delay is out of range; use 0ms to 60s";
    case ValidationError::JitterOutOfRange:
        return "--jitter is out of range; use 0ms to 60s";
    case ValidationError::LossOutOfRange:
        return "--loss is out of range; use 0 <= loss < 100";
    case ValidationError::InvalidLossDigits:
        return "--loss contains invalid fractional digits";
    case ValidationError::JitterRequiresDelay:
        return "--jitter requires a positive --delay";
    case ValidationError::NoPositiveEffect:
        return "specify a positive --delay or --loss";
    }
    return "invalid network settings";
}

} // namespace

int main(int argc, char* argv[])
{
    using namespace netchaos;

    const auto parsed = cli::parse(argc, argv);
    if (const auto* help = std::get_if<cli::HelpRequest>(&parsed)) {
        cli::printHelp(std::cout, help->command);
        return helpExitCode;
    }
    if (const auto* error = std::get_if<cli::UsageError>(&parsed)) {
        std::cerr << "netchaos: " << error->message << '\n';
        cli::printHelpHint(std::cerr, error->command);
        return usageExitCode;
    }

    infrastructure::PosixProcessRunner runner;
    infrastructure::TcNetworkController controller(runner);
    const auto& command = std::get<application::Command>(parsed);
    const auto result = application::dispatch(command, controller);
    if (const auto* error = std::get_if<domain::ValidationError>(&result)) {
        std::cerr << "netchaos: " << validationMessage(*error) << '\n';
        cli::printHelpHint(std::cerr, application::CommandKind::Apply);
        return usageExitCode;
    }
    const auto& interfaceName = std::visit([](const auto& item) -> const domain::NetworkInterface& {
        return item.interfaceName;
    }, command);
    if (const auto* error = std::get_if<application::NetworkError>(&result)) {
        const char* operation = std::holds_alternative<application::ApplyCommand>(command) ? "apply" :
            std::holds_alternative<application::StatusCommand>(command) ? "status" : "reset";
        std::cerr << "netchaos: " << operation << " on ";
        printInterface(std::cerr, interfaceName);
        std::cerr << ": " << error->detail << '\n';
        return operationErrorExitCode;
    }
    if (const auto* applied = std::get_if<application::Applied>(&result)) {
        std::cout << (applied->updated ? "Updated" : "Applied") << " NetChaos on ";
        printInterface(std::cout, interfaceName);
        std::cout << '\n';
        printEffects(applied->effects);
        return 0;
    }
    if (const auto* state = std::get_if<application::NetworkStatus>(&result)) {
        std::cout << "NetChaos " << (state->effects ? "active" : "inactive") << " on ";
        printInterface(std::cout, interfaceName);
        if (state->root) {
            std::cout << " (root " << state->root->kind << ' ' << state->root->handle << ')';
        }
        std::cout << '\n';
        if (state->effects) {
            printEffects(*state->effects);
        }
        return 0;
    }
    const auto reset = std::get<application::ResetState>(result);
    std::cout << (reset == application::ResetState::Removed ? "Removed NetChaos qdisc from " :
                  "NetChaos already inactive on ");
    printInterface(std::cout, interfaceName);
    std::cout << '\n';
    return 0;
}