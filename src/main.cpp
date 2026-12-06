#include "netchaos/application/Application.hpp"
#include "netchaos/cli/CliParser.hpp"
#include "netchaos/cli/HelpFormatter.hpp"

#include <iostream>

namespace {

constexpr int helpExitCode = 0;
constexpr int notImplementedExitCode = 1;
constexpr int usageExitCode = 2;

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

    const auto result = application::dispatch(std::get<application::Command>(parsed));
    if (const auto* error = std::get_if<domain::ValidationError>(&result)) {
        std::cerr << "netchaos: " << validationMessage(*error) << '\n';
        cli::printHelpHint(std::cerr, application::CommandKind::Apply);
        return usageExitCode;
    }
    const auto incomplete = std::get<application::NotImplemented>(result);
    std::cerr << "netchaos: " << cli::commandName(incomplete.command)
              << ": network operation is not implemented (stage 3).\n";
    return notImplementedExitCode;
}