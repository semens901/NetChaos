#include "netchaos/infrastructure/TcNetworkController.hpp"

#include <catch2/catch_test_macros.hpp>

#include <utility>

namespace infra = netchaos::infrastructure;
namespace app = netchaos::application;
namespace domain = netchaos::domain;
using namespace std::chrono_literals;

namespace {

constexpr auto baseline = "qdisc fq_codel 0: root refcnt 2 limit 10240p flows 1024\n";
constexpr auto active = "qdisc netem 1a: root refcnt 2 limit 1000 delay 100ms 20ms loss 1% seed 42\n";

infra::ProcessResult success(std::string text = {})
{
    return {infra::Exited{0}, std::move(text), {}};
}

class ScriptedRunner final : public infra::IProcessRunner {
public:
    explicit ScriptedRunner(std::vector<infra::ProcessResult> replies) : replies_(std::move(replies)) {}

    infra::ProcessResult run(const std::string& path, const std::vector<std::string>& args) override
    {
        REQUIRE(calls.size() < replies_.size());
        calls.push_back({path, args});
        return replies_[calls.size() - 1];
    }

    std::vector<infra::ProcessCommand> calls;

private:
    std::vector<infra::ProcessResult> replies_;
};

domain::ValidatedNetworkSettings validated(domain::NetworkSettings settings)
{
    auto result = domain::ValidatedNetworkSettings::from(std::move(settings));
    REQUIRE(std::holds_alternative<domain::ValidatedNetworkSettings>(result));
    return std::get<domain::ValidatedNetworkSettings>(std::move(result));
}

unsigned fixtureIndex(const char*) { return 7; }

void checkPreflight(const ScriptedRunner& runner)
{
    REQUIRE(runner.calls.size() >= 3);
    CHECK(runner.calls[0].arguments == std::vector<std::string>{"qdisc", "show", "dev", "fixture0", "invisible"});
    CHECK(runner.calls[1].arguments == std::vector<std::string>{"class", "show", "dev", "fixture0"});
    CHECK(runner.calls[2].arguments == std::vector<std::string>{"filter", "show", "dev", "fixture0"});
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(runner.calls[i].executable == "/usr/bin/tc");
    }
}

template<class Result>
void checkError(const Result& result, app::NetworkErrorKind kind)
{
    REQUIRE(std::holds_alternative<app::NetworkError>(result));
    CHECK(std::get<app::NetworkError>(result).kind == kind);
}

} // namespace

TEST_CASE("Apply inspects dependencies before a single add or change and reads back state", "[mutation]")
{
    for (const bool update : {false, true}) {
        CAPTURE(update);
        ScriptedRunner runner({success(update ? active : baseline), success(), success(), success(), success(active)});
        infra::TcNetworkController controller(runner, fixtureIndex);
        const auto result = controller.apply("fixture0", validated({100ms, 20ms, domain::PacketLoss{1, ""}}));
        const auto* applied = std::get_if<app::Applied>(&result);
        REQUIRE(applied != nullptr);
        CHECK(applied->updated == update);
        CHECK(applied->effects.jitter == "20ms");
        REQUIRE(runner.calls.size() == 5);
        checkPreflight(runner);
        CHECK(runner.calls[3].executable == "/usr/bin/sudo");
        CHECK(runner.calls[3].arguments == std::vector<std::string>{"-n", "/usr/bin/tc", "qdisc",
              update ? "change" : "add", "dev", "fixture0", "root", "handle", "1a:", "netem",
              "delay", "100ms", "20ms", "loss", "random", "1%"});
        CHECK(runner.calls[4].executable == "/usr/bin/tc");
        CHECK(runner.calls[4].arguments == runner.calls[0].arguments);
    }
}

TEST_CASE("Apply refuses foreign, dependent and uninspectable state before any write", "[mutation]")
{
    const auto settings = validated({1ms, {}, {}});
    for (const auto* root : {"qdisc netem 2a: root limit 1000 delay 5ms\n",
                             "qdisc fq_codel 0: root ingress_block 2\n",
                             "qdisc netem 1a: root limit 1000 delay 5ms\nqdisc pfifo 7: parent 1a:1 limit 5p\n"}) {
        CAPTURE(root);
        ScriptedRunner runner({success(root)});
        infra::TcNetworkController controller(runner, fixtureIndex);
        checkError(controller.apply("fixture0", settings), app::NetworkErrorKind::Conflict);
    }
    ScriptedRunner classes({success(baseline), success("class unexpected\n")});
    infra::TcNetworkController hasClass(classes, fixtureIndex);
    checkError(hasClass.apply("fixture0", settings), app::NetworkErrorKind::Conflict);

    ScriptedRunner filters({success(baseline), success(), success("filter unexpected\n")});
    infra::TcNetworkController hasFilter(filters, fixtureIndex);
    checkError(hasFilter.apply("fixture0", settings), app::NetworkErrorKind::Conflict);

    ScriptedRunner broken({success(baseline), success(), {infra::Exited{1}, {}, "Dump terminated\n"}});
    infra::TcNetworkController cannotCheck(broken, fixtureIndex);
    checkError(cannotCheck.apply("fixture0", settings), app::NetworkErrorKind::CommandFailed);

    ScriptedRunner noCalls({});
    infra::TcNetworkController noDevice(noCalls, [](const char*) { return 0u; });
    checkError(noDevice.apply("if7", settings), app::NetworkErrorKind::InterfaceNotFound);
    checkError(noDevice.apply("fixture0", validated({{}, {}, domain::PacketLoss{99, std::string(30, '9')}})),
               app::NetworkErrorKind::UnsupportedLoss);
    CHECK(noCalls.calls.empty());
}

TEST_CASE("Apply reports permission failures and never retries or claims unconfirmed success", "[mutation]")
{
    const auto settings = validated({100ms, {}, {}});
    ScriptedRunner refused({success(baseline), success(), success(), {infra::Exited{1}, {}, "sudo: a password is required\n"}});
    infra::TcNetworkController denied(refused, fixtureIndex);
    checkError(denied.apply("fixture0", settings), app::NetworkErrorKind::Permission);
    REQUIRE(refused.calls.size() == 4);
    CHECK(refused.calls.back().executable == "/usr/bin/sudo");

    ScriptedRunner unconfirmed({success(baseline), success(), success(), success(), success(baseline)});
    infra::TcNetworkController notInstalled(unconfirmed, fixtureIndex);
    checkError(notInstalled.apply("fixture0", settings), app::NetworkErrorKind::Unconfirmed);
    REQUIRE(unconfirmed.calls.size() == 5);
    CHECK(unconfirmed.calls.back().executable == "/usr/bin/tc");
}

TEST_CASE("Reset checks dependencies, deletes by root handle and kind, and verifies removal", "[mutation]")
{
    ScriptedRunner runner({success(active), success(), success(), success(), success(baseline)});
    infra::TcNetworkController controller(runner, fixtureIndex);
    const auto result = controller.reset("fixture0");
    REQUIRE(std::holds_alternative<app::ResetState>(result));
    CHECK(std::get<app::ResetState>(result) == app::ResetState::Removed);
    REQUIRE(runner.calls.size() == 5);
    checkPreflight(runner);
    CHECK(runner.calls[3].executable == "/usr/bin/sudo");
    CHECK(runner.calls[3].arguments == std::vector<std::string>{"-n", "/usr/bin/tc", "qdisc", "del",
          "dev", "fixture0", "root", "handle", "1a:", "netem"});
    CHECK(runner.calls[4].executable == "/usr/bin/tc");
    CHECK(runner.calls[4].arguments == runner.calls[0].arguments);
}

TEST_CASE("Reset never writes when inactive, foreign or dependent queues are found", "[mutation]")
{
    for (const auto* inactive : {baseline, ""}) {
        ScriptedRunner runner({success(inactive)});
        infra::TcNetworkController controller(runner, fixtureIndex);
        const auto result = controller.reset("fixture0");
        REQUIRE(std::holds_alternative<app::ResetState>(result));
        CHECK(std::get<app::ResetState>(result) == app::ResetState::AlreadyInactive);
        CHECK(runner.calls.size() == 1);
    }
    for (const auto* root : {"qdisc netem 2a: root limit 1000 delay 5ms\n", "qdisc fq_codel 1a: root\n",
                             "qdisc netem 1a: root limit 1000 delay 5ms\nqdisc pfifo 7: parent 1a:1 limit 5p\n"}) {
        CAPTURE(root);
        ScriptedRunner runner({success(root)});
        infra::TcNetworkController controller(runner, fixtureIndex);
        checkError(controller.reset("fixture0"), app::NetworkErrorKind::Conflict);
    }
    ScriptedRunner filters({success(active), success(), success("filter unexpected\n")});
    infra::TcNetworkController hasFilter(filters, fixtureIndex);
    checkError(hasFilter.reset("fixture0"), app::NetworkErrorKind::Conflict);
}

TEST_CASE("Reset does not retry failed deletion or report success without readback", "[mutation]")
{
    ScriptedRunner failed({success(active), success(), success(), {infra::Exited{2}, {}, "Invalid handle\n"}});
    infra::TcNetworkController cannotDelete(failed, fixtureIndex);
    checkError(cannotDelete.reset("fixture0"), app::NetworkErrorKind::CommandFailed);
    REQUIRE(failed.calls.size() == 4);
    CHECK(failed.calls.back().executable == "/usr/bin/sudo");

    ScriptedRunner unconfirmed({success(active), success(), success(), success(), success(active)});
    infra::TcNetworkController stillInstalled(unconfirmed, fixtureIndex);
    checkError(stillInstalled.reset("fixture0"), app::NetworkErrorKind::Unconfirmed);
    REQUIRE(unconfirmed.calls.size() == 5);
    CHECK(unconfirmed.calls.back().executable == "/usr/bin/tc");
}

TEST_CASE("Apply does not confirm a change that leaves the old effects in place", "[mutation]")
{
    ScriptedRunner runner({success(active), success(), success(), success(), success(active)});
    infra::TcNetworkController controller(runner, fixtureIndex);
    checkError(controller.apply("fixture0", validated({150ms, 10ms, {}})), app::NetworkErrorKind::Unconfirmed);
    CHECK(runner.calls.size() == 5);
}

TEST_CASE("Apply verifies effects at tc display precision", "[mutation]")
{
    const auto settings = validated({1234ms, 0ms, domain::PacketLoss{1, "234567"}});
    const auto* readback = "qdisc netem 1a: root limit 1000 delay 1.23s loss 1.23457%\n";
    ScriptedRunner runner({success(baseline), success(), success(), success(), success(readback)});
    infra::TcNetworkController controller(runner, fixtureIndex);
    const auto result = controller.apply("fixture0", settings);
    REQUIRE(std::holds_alternative<app::Applied>(result));
    CHECK(std::get<app::Applied>(result).effects.loss == "1.23457%");
}

TEST_CASE("Reset does not confirm an unexpected final queue state", "[mutation]")
{
    for (const auto* readback : {"qdisc fq_codel 2a: root\n", "qdisc noqueue 0: root\nqdisc clsact ffff: parent ffff:fff1\n"}) {
        CAPTURE(readback);
        ScriptedRunner runner({success(active), success(), success(), success(), success(readback)});
        infra::TcNetworkController controller(runner, fixtureIndex);
        checkError(controller.reset("fixture0"), app::NetworkErrorKind::Unconfirmed);
        REQUIRE(runner.calls.size() == 5);
        CHECK(runner.calls.back().executable == "/usr/bin/tc");
    }
}