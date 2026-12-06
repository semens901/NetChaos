#include "netchaos/cli/CliParser.hpp"

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <string_view>
#include <vector>

namespace {

namespace app = netchaos::application;
namespace cli = netchaos::cli;

cli::ParseResult parse(std::initializer_list<const char*> args)
{
    std::vector<const char*> argv{"netchaos"};
    argv.insert(argv.end(), args.begin(), args.end());
    return cli::parse(static_cast<int>(argv.size()), argv.data());
}

app::ApplyCommand getApply(const cli::ParseResult& parsed)
{
    const auto* command = std::get_if<app::Command>(&parsed);
    REQUIRE(command != nullptr);
    const auto* apply = std::get_if<app::ApplyCommand>(command);
    REQUIRE(apply != nullptr);
    return *apply;
}

void checkError(const cli::ParseResult& parsed, std::string_view messagePart)
{
    const auto* error = std::get_if<cli::UsageError>(&parsed);
    REQUIRE(error != nullptr);
    CHECK(error->message.find(messagePart) != std::string::npos);
}

} // namespace

TEST_CASE("CLI builds typed apply, status and reset commands", "[cli]")
{
    const auto apply = getApply(parse({"apply", "--delay", "2s", "--interface=test0",
                                      "--jitter=2500ms", "--loss", "5.25"}));
    CHECK(apply.interfaceName == "test0");
    CHECK(apply.settings.delay == std::chrono::milliseconds{2000});
    CHECK(apply.settings.jitter == std::chrono::milliseconds{2500});
    REQUIRE(apply.settings.loss.has_value());
    CHECK(apply.settings.loss->wholePercent == 5);
    CHECK(apply.settings.loss->fractionalDigits == "25");

    const auto status = parse({"status", "--interface", "interface not on the system"});
    REQUIRE(std::holds_alternative<app::Command>(status));
    const auto* show = std::get_if<app::StatusCommand>(&std::get<app::Command>(status));
    REQUIRE(show != nullptr);
    CHECK(show->interfaceName == "interface not on the system");

    const auto reset = parse({"reset", "--interface=--unusual"});
    REQUIRE(std::holds_alternative<app::Command>(reset));
    const auto* clear = std::get_if<app::ResetCommand>(&std::get<app::Command>(reset));
    REQUIRE(clear != nullptr);
    CHECK(clear->interfaceName == "--unusual");
}

TEST_CASE("CLI rejects invalid command and option syntax", "[cli]")
{
    checkError(parse({}), "specify a command");
    checkError(parse({"other"}), "unknown command");
    checkError(parse({"apply", "--delay", "1s"}), "required --interface");
    checkError(parse({"status"}), "required --interface");
    checkError(parse({"reset"}), "required --interface");
    checkError(parse({"status", "--interface"}), "missing value for --interface");
    checkError(parse({"apply", "--interface", "--delay", "1s"}), "missing value for --interface");
    checkError(parse({"status", "--interface", ""}), "--interface must not be empty");
    checkError(parse({"reset", "--interface="}), "--interface must not be empty");
    checkError(parse({"status", "--interface=test0", "--bad"}), "unknown option");
    checkError(parse({"reset", "--interface=test0", "extra"}), "unexpected positional argument");
    checkError(parse({"status", "--interface", "test0", "--interface=test1"}), "must not be repeated");

    for (const auto* name : {"--delay", "--jitter", "--loss"}) {
        CAPTURE(name);
        checkError(parse({"status", name, "1"}), "only supported by apply");
        checkError(parse({"reset", name, "1"}), "only supported by apply");
        checkError(parse({"apply", "--interface=test0", name}), "missing value");
        checkError(parse({"apply", "--interface=test0", name, ""}), "must not be empty");
        checkError(parse({"apply", "--interface=test0", name, "1", name, "2"}), "must not be repeated");
    }
}

TEST_CASE("CLI recognizes help independently of required options", "[cli]")
{
    for (const auto* flag : {"--help", "-h"}) {
        CAPTURE(flag);
        const auto general = parse({flag});
        REQUIRE(std::holds_alternative<cli::HelpRequest>(general));
        CHECK_FALSE(std::get<cli::HelpRequest>(general).command.has_value());
        for (const auto* name : {"apply", "status", "reset"}) {
            CAPTURE(name);
            const auto result = parse({name, flag});
            REQUIRE(std::holds_alternative<cli::HelpRequest>(result));
            CHECK(std::get<cli::HelpRequest>(result).command.has_value());
        }
    }
    checkError(parse({"--help", "apply"}), "on its own");
    checkError(parse({"status", "--help", "--bogus"}), "on its own");
}

TEST_CASE("CLI converts whole durations and rejects malformed or overflowing durations", "[cli][duration]")
{
    struct Example {
        const char* text;
        int milliseconds;
    };
    for (const auto& example : {Example{"0ms", 0}, {"1ms", 1}, {"200ms", 200},
                                {"1s", 1000}, {"60s", 60000}, {"60000ms", 60000}}) {
        CAPTURE(example.text);
        const auto apply = getApply(parse({"apply", "--interface=test0", "--delay", example.text}));
        CHECK(apply.settings.delay == std::chrono::milliseconds{example.milliseconds});
    }
    checkError(parse({"apply", "--interface=test0", "--delay", "-1ms"}), "nonnegative");
    checkError(parse({"apply", "--interface=test0", "--delay", "5"}), "add a duration unit");
    checkError(parse({"apply", "--interface=test0", "--delay", "1us"}), "duration unit");
    checkError(parse({"apply", "--interface=test0", "--delay", "1.5s"}), "whole numbers");
    checkError(parse({"apply", "--interface=test0", "--delay", "oops"}), "nonnegative");
    checkError(parse({"apply", "--interface=test0", "--delay", "999999999999999999999999ms"}), "out of range");
    checkError(parse({"apply", "--interface=test0", "--jitter", "999999999999999999s"}), "out of range");
}

TEST_CASE("CLI parses decimal loss exactly and rejects other notations", "[cli][loss]")
{
    struct Example {
        const char* text;
        unsigned int whole;
        const char* fraction;
    };
    for (const auto& example : {Example{"0", 0, ""}, {"5", 5, ""}, {"0.50", 0, "5"},
                                {"99.999999999999999999", 99, "999999999999999999"},
                                {"000.0000000000000000000001", 0, "0000000000000000000001"}}) {
        CAPTURE(example.text);
        const auto apply = getApply(parse({"apply", "--interface=test0", "--loss", example.text}));
        REQUIRE(apply.settings.loss.has_value());
        CHECK(apply.settings.loss->wholePercent == example.whole);
        CHECK(apply.settings.loss->fractionalDigits == example.fraction);
    }
    for (const auto* text : {"-1", "+1", "5%", "0,5", "NaN", "infinity", "1e1", "oops",
                            ".5", "5.", "1..2", " 5", "5 "}) {
        CAPTURE(text);
        checkError(parse({"apply", "--interface=test0", "--loss", text}), "optional decimal point");
    }
    checkError(parse({"apply", "--interface=test0", "--loss", "999999999999999999999999"}), "out of range");
}