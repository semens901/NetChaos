#include "netchaos/infrastructure/TcCommandBuilder.hpp"

#include <catch2/catch_test_macros.hpp>

#include <utility>

namespace infra = netchaos::infrastructure;
namespace domain = netchaos::domain;
using namespace std::chrono_literals;

namespace {

infra::TcBuildResult build(domain::NetworkSettings settings, infra::ApplyMode mode = infra::ApplyMode::Add)
{
    auto validated = domain::ValidatedNetworkSettings::from(std::move(settings));
    REQUIRE(std::holds_alternative<domain::ValidatedNetworkSettings>(validated));
    return infra::buildTcApply("test if;name", std::get<domain::ValidatedNetworkSettings>(validated), mode);
}

void checkAdd(domain::NetworkSettings settings, std::initializer_list<std::string> tail)
{
    const auto result = build(std::move(settings));
    const auto* command = std::get_if<infra::ProcessCommand>(&result);
    REQUIRE(command != nullptr);
    CHECK(command->executable == "tc");
    std::vector<std::string> expected{"qdisc", "add", "dev", "test if;name", "root", "handle", "1a:", "netem"};
    expected.insert(expected.end(), tail.begin(), tail.end());
    CHECK(command->arguments == expected);
}

} // namespace

TEST_CASE("Builder emits separate tc arguments for validated effects", "[builder]")
{
    const domain::PacketLoss loss{0, "125"};
    checkAdd({2s, {}, {}}, {"delay", "2000ms"});
    checkAdd({200ms, 300ms, {}}, {"delay", "200ms", "300ms"});
    checkAdd({{}, {}, loss}, {"loss", "random", "0.125%"});
    checkAdd({1s, {}, loss}, {"delay", "1000ms", "loss", "random", "0.125%"});
    checkAdd({2s, 20ms, loss}, {"delay", "2000ms", "20ms", "loss", "random", "0.125%"});
    checkAdd({0ms, {}, loss}, {"delay", "0ms", "loss", "random", "0.125%"});
    checkAdd({1ms, 0ms, domain::PacketLoss{}}, {"delay", "1ms", "0ms", "loss", "random", "0%"});
}

TEST_CASE("Builder rejects loss quantized to an endpoint", "[builder]")
{
    const auto tiny = build({1ms, {}, domain::PacketLoss{0, "0000000116"}});
    const auto nearlyFull = build({1ms, {}, domain::PacketLoss{99, "9999999884"}});
    REQUIRE(std::holds_alternative<infra::TcBuildError>(tiny));
    REQUIRE(std::holds_alternative<infra::TcBuildError>(nearlyFull));
    CHECK(std::get<infra::TcBuildError>(tiny) == infra::TcBuildError::LossRoundsToZero);
    CHECK(std::get<infra::TcBuildError>(nearlyFull) == infra::TcBuildError::LossRoundsToFull);
    checkAdd({{}, {}, domain::PacketLoss{0, "0000000117"}}, {"loss", "random", "0.0000000117%"});
    checkAdd({{}, {}, domain::PacketLoss{99, "9999999883"}}, {"loss", "random", "99.9999999883%"});
    CHECK(std::holds_alternative<infra::TcBuildError>(build({1ms, {}, domain::PacketLoss{99, std::string(30, '9')}})));
    CHECK(std::holds_alternative<infra::TcBuildError>(build({1ms, {}, domain::PacketLoss{0, std::string(400, '0') + '1'}})));
}

TEST_CASE("Builder targets only the reserved root and clears omitted effects on change", "[builder]")
{
    const auto result = build({{}, {}, domain::PacketLoss{5, ""}}, infra::ApplyMode::Change);
    const auto* command = std::get_if<infra::ProcessCommand>(&result);
    REQUIRE(command != nullptr);
    CHECK(command->executable == "tc");
    CHECK(command->arguments == std::vector<std::string>{"qdisc", "change", "dev", "test if;name", "root",
          "handle", "1a:", "netem", "delay", "0ms", "0ms", "loss", "random", "5%"});

    const auto show = infra::buildTcShow("test0");
    CHECK(show.executable == "tc");
    CHECK(show.arguments == std::vector<std::string>{"qdisc", "show", "dev", "test0"});
    const auto reset = infra::buildTcReset("test0");
    CHECK(reset.executable == "tc");
    CHECK(reset.arguments == std::vector<std::string>{"qdisc", "del", "dev", "test0", "root", "handle", "1a:", "netem"});
}