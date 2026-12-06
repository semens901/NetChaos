#include "netchaos/cli/HelpFormatter.hpp"

#include <ostream>

namespace netchaos::cli {

std::string_view commandName(application::CommandKind command)
{
    switch (command) {
    case application::CommandKind::Apply:
        return "apply";
    case application::CommandKind::Status:
        return "status";
    case application::CommandKind::Reset:
        return "reset";
    }
    return {};
}

void printHelp(std::ostream& out, std::optional<application::CommandKind> command)
{
    if (!command) {
        out << "NetChaos tests client applications under unstable network conditions.\n"
               "Use apply and reset only on the designated test interface in an isolated VM.\n\n"
               "Usage: netchaos <command> --interface <name> [options]\n"
               "       netchaos (--help|-h)\n\n"
               "Commands (each requires --interface):\n"
               "  apply   Apply delay, jitter or packet loss\n"
               "  status  Show the current network settings\n"
               "  reset   Remove the settings applied by NetChaos\n\n"
               "Use 'netchaos <command> --help' for command options and ranges.\n"
               "Example: netchaos apply --interface enp0s3 --delay 200ms\n";
        return;
    }

    const auto name = commandName(*command);
    out << "Usage: netchaos " << name << " --interface <name>";
    if (*command == application::CommandKind::Apply) {
        out << " [--delay <duration>] [--jitter <duration>] [--loss <percent>]";
    }
    out << "\n       netchaos " << name << " (--help|-h)\n\n"
           "  --interface <name>   Required, nonempty network interface name.\n";
    if (*command != application::CommandKind::Status) {
        out << "This command can change the network. Use it only on the designated test interface in an isolated VM.\n";
    }
    if (*command == application::CommandKind::Apply) {
        out << "  --delay <duration>   Whole number with ms or s, from 0ms to 60s inclusive.\n"
               "  --jitter <duration>  Same format and range; requires a positive --delay.\n"
               "                       May exceed --delay.\n"
               "  --loss <percent>     Digits or digits.digits without %, from 0 to less than 100.\n"
               "At least one of --delay or --loss must be positive.\n";
    }
    out << "Options also accept --option=value. Use --interface=<name> for names starting with '-'.\n"
           "  --help, -h          Show this help (use on its own after the command).\n\n"
           "Example: netchaos " << name << " --interface enp0s3";
    if (*command == application::CommandKind::Apply) {
        out << " --delay 200ms --jitter 50ms --loss 0.5";
    }
    out << '\n';
}

void printHelpHint(std::ostream& out, std::optional<application::CommandKind> command)
{
    out << "See 'netchaos ";
    if (command) {
        out << commandName(*command) << ' ';
    }
    out << "--help'.\n";
}

} // namespace netchaos::cli