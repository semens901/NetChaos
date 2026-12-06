#include "netchaos/infrastructure/TcNetworkController.hpp"
#include "netchaos/infrastructure/TcStatusParser.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>

namespace infra = netchaos::infrastructure;
namespace app = netchaos::application;

namespace {

class FakeRunner final : public infra::IProcessRunner {
public:
    infra::ProcessResult run(const std::string& path, const std::vector<std::string>& args) override
    {
        ++calls;
        executable = path;
        arguments = args;
        return result;
    }

    int calls = 0;
    std::string executable;
    std::vector<std::string> arguments;
    infra::ProcessResult result{infra::Exited{0}, {}, {}};
};

} // namespace

TEST_CASE("Status parser reads the supported netem text fields", "[status]")
{
    // Source-derived examples; real platform output is verified separately.
    const auto current = infra::parseTcQdisc("qdisc netem 001A: root refcnt 2 limit 1000 delay 100ms 20ms loss 1% seed 42\n");
    const auto* snapshot = std::get_if<infra::QdiscSnapshot>(&current);
    REQUIRE(snapshot != nullptr);
    REQUIRE(snapshot->status.root);
    CHECK(snapshot->status.root->handle == "1a:");
    REQUIRE(snapshot->status.effects);
    CHECK(snapshot->status.effects->delay == "100ms");
    CHECK(snapshot->status.effects->jitter == "20ms");
    CHECK(snapshot->status.effects->loss == "1%");

    const auto legacy = infra::parseTcQdisc("qdisc netem 1a: root limit 1000 loss 2.32831e-08%\n");
    snapshot = std::get_if<infra::QdiscSnapshot>(&legacy);
    REQUIRE(snapshot != nullptr);
    REQUIRE(snapshot->status.effects);
    CHECK(snapshot->status.effects->delay == "0ms");
    CHECK(snapshot->status.effects->loss == "2.32831e-08%");
}

TEST_CASE("Status distinguishes a foreign queue, missing root and ambiguous output", "[status]")
{
    const auto foreign = infra::parseTcQdisc("qdisc netem 2a: root refcnt 2 limit 1000 delay 100ms\n"
                                           "qdisc pfifo 10: parent 2a:1 limit 1000p\n");
    const auto* snapshot = std::get_if<infra::QdiscSnapshot>(&foreign);
    REQUIRE(snapshot != nullptr);
    REQUIRE(snapshot->status.root);
    CHECK(snapshot->status.root->handle == "2a:");
    CHECK_FALSE(snapshot->status.effects);
    CHECK(snapshot->hasOtherQueues);

    const auto empty = infra::parseTcQdisc(" \n");
    REQUIRE(std::holds_alternative<infra::QdiscSnapshot>(empty));
    CHECK_FALSE(std::get<infra::QdiscSnapshot>(empty).status.root);

    for (const char* output : {"[]", "qdisc netem 1a:", "qdisc netem 1a: root delay 1ms",
                               "qdisc netem 1a: root limit 1000 delay 1ms 5%",
                               "qdisc netem 1a: root limit 1000 loss unknown",
                               "qdisc fq_codel 0: root\nqdisc netem 1a: root limit 1000 delay 1ms\n"}) {
        CAPTURE(output);
        const auto parsed = infra::parseTcQdisc(output);
        REQUIRE(std::holds_alternative<app::NetworkError>(parsed));
        CHECK(std::get<app::NetworkError>(parsed).kind == app::NetworkErrorKind::Parse);
    }
    for (const char* output : {"qdisc fq_codel 1A: root\n", "qdisc netem 1a: parent 20:1 limit 1000 delay 5ms\n"}) {
        CAPTURE(output);
        const auto parsed = infra::parseTcQdisc(output);
        REQUIRE(std::holds_alternative<app::NetworkError>(parsed));
        CHECK(std::get<app::NetworkError>(parsed).kind == app::NetworkErrorKind::Conflict);
    }
}

TEST_CASE("Controller status calls tc without sudo and handles diagnostics", "[status]")
{
    FakeRunner runner;
    infra::TcNetworkController controller(runner, [](const char*) { return 1u; });
    runner.result.stdoutText = "qdisc fq_codel 0: root refcnt 2 limit 10240p\n";
    const auto state = controller.status("fixture0");
    REQUIRE(std::holds_alternative<app::NetworkStatus>(state));
    CHECK(runner.executable == "/usr/bin/tc");
    CHECK(runner.arguments == std::vector<std::string>{"qdisc", "show", "dev", "fixture0"});

    runner.result = {infra::LaunchError{ENOENT}, {}, {}};
    CHECK(std::get<app::NetworkError>(controller.status("fixture0")).kind == app::NetworkErrorKind::ToolNotFound);
    runner.result = {infra::Exited{1}, {}, "Cannot find device \"fixture0\"\n"};
    CHECK(std::get<app::NetworkError>(controller.status("fixture0")).kind == app::NetworkErrorKind::InterfaceNotFound);
    runner.result = {infra::Exited{0}, {}, "unexpected warning\n"};
    CHECK(std::get<app::NetworkError>(controller.status("fixture0")).kind == app::NetworkErrorKind::Parse);
    const auto calls = runner.calls;
    CHECK(std::get<app::NetworkError>(controller.status("fixture0-name-that-is-too-long")).kind == app::NetworkErrorKind::InvalidInterface);
    CHECK(runner.calls == calls);
}

TEST_CASE("Status rejects incomplete qdisc listings", "[status]")
{
    for (const auto* output : {"qdisc fq_codel 0: root", "qdisc netem 1a: root limit 1000 delay 5ms",
                               "qdisc pfifo 7: parent 1a:1 limit 5p\n"}) {
        CAPTURE(output);
        const auto parsed = infra::parseTcQdisc(output);
        REQUIRE(std::holds_alternative<app::NetworkError>(parsed));
        CHECK(std::get<app::NetworkError>(parsed).kind == app::NetworkErrorKind::Parse);
    }
}