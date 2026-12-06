#include "netchaos/infrastructure/IProcessRunner.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <chrono>
#include <csignal>

namespace infra = netchaos::infrastructure;

TEST_CASE("Runner captures stdout and stderr with EOF on stdin", "[process]")
{
    infra::PosixProcessRunner runner;
    const auto result = runner.run(NETCHAOS_PROCESS_HELPER, {"streams"});
    const auto* exit = std::get_if<infra::Exited>(&result.outcome);
    REQUIRE(exit != nullptr);
    CHECK(exit->code == 0);
    CHECK(result.stdoutText == "output\n");
    CHECK(result.stderrText == "diagnostic\n");
}

TEST_CASE("Runner distinguishes launch failure, exit 127 and signal", "[process]")
{
    infra::PosixProcessRunner runner;
    const auto missing = runner.run(NETCHAOS_PROCESS_HELPER ".missing", {});
    REQUIRE(std::holds_alternative<infra::LaunchError>(missing.outcome));
    CHECK(std::get<infra::LaunchError>(missing.outcome).error == ENOENT);

    const auto result = runner.run(NETCHAOS_PROCESS_HELPER, {"exit"});
    REQUIRE(std::holds_alternative<infra::Exited>(result.outcome));
    CHECK(std::get<infra::Exited>(result.outcome).code == 127);

    const auto killed = runner.run(NETCHAOS_PROCESS_HELPER, {"signal"});
    REQUIRE(std::holds_alternative<infra::Signaled>(killed.outcome));
    CHECK(std::get<infra::Signaled>(killed.outcome).signal == SIGKILL);
    CHECK(killed.stderrText == "before signal\n");
}

TEST_CASE("Runner preserves argument boundaries and rejects embedded NUL", "[process]")
{
    infra::PosixProcessRunner runner;
    const auto result = runner.run(NETCHAOS_PROCESS_HELPER, {"args", "two words", "$(literal);*", ""});
    REQUIRE(std::holds_alternative<infra::Exited>(result.outcome));
    CHECK(std::get<infra::Exited>(result.outcome).code == 0);
    CHECK(result.stdoutText == "9:two words\n12:$(literal);*\n0:\n");

    const auto bad = runner.run(NETCHAOS_PROCESS_HELPER, {std::string("a\0b", 3)});
    REQUIRE(std::holds_alternative<infra::LaunchError>(bad.outcome));
    CHECK(std::get<infra::LaunchError>(bad.outcome).error == EINVAL);
}

TEST_CASE("Runner drains both streams beyond pipe capacity", "[process]")
{
    infra::PosixProcessRunner runner;
    const auto result = runner.run(NETCHAOS_PROCESS_HELPER, {"large"});
    REQUIRE(std::holds_alternative<infra::Exited>(result.outcome));
    CHECK(std::get<infra::Exited>(result.outcome).code == 0);
    CHECK(result.stdoutText == std::string(1024 * 1024, 'o'));
    CHECK(result.stderrText == std::string(1024 * 1024, 'e'));
}

TEST_CASE("Runner has a deadline both with open pipes and after EOF", "[process]")
{
    using namespace std::chrono_literals;
    for (const auto* mode : {"slow-output", "slow-after-eof"}) {
        CAPTURE(mode);
        infra::PosixProcessRunner runner(500ms);
        const auto start = std::chrono::steady_clock::now();
        const auto result = runner.run(NETCHAOS_PROCESS_HELPER, {mode});
        const auto* error = std::get_if<infra::RunnerError>(&result.outcome);
        REQUIRE(error != nullptr);
        CHECK(error->error == ETIMEDOUT);
        CHECK(result.stderrText == "before wait\n");
        CHECK(std::chrono::steady_clock::now() - start < 2s);
    }
}