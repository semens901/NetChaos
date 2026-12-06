#include "netchaos/application/Application.hpp"

#include <catch2/catch_test_macros.hpp>

namespace app = netchaos::application;
namespace domain = netchaos::domain;
using namespace std::chrono_literals;

namespace {

class FakeController final : public app::INetworkController {
public:
    app::ApplyResult apply(const domain::NetworkInterface& interfaceName,
                          const domain::ValidatedNetworkSettings& settings) override
    {
        seenInterface = interfaceName;
        seenSettings = settings.settings();
        return applyResult;
    }

    app::StatusResult status(const domain::NetworkInterface& interfaceName) override
    {
        seenInterface = interfaceName;
        return result;
    }

    app::ResetResult reset(const domain::NetworkInterface& interfaceName) override
    {
        seenInterface = interfaceName;
        return resetResult;
    }

    std::string seenInterface;
    std::optional<domain::NetworkSettings> seenSettings;
    app::ApplyResult applyResult = app::Applied{false, {}};
    app::StatusResult result = app::NetworkStatus{};
    app::ResetResult resetResult = app::ResetState::AlreadyInactive;
};

} // namespace

TEST_CASE("Application forwards validated settings and propagates apply results", "[application]")
{
    FakeController controller;
    const auto apply = app::dispatch(app::ApplyCommand{"example", {200ms, 300ms, std::nullopt}}, controller);
    REQUIRE(std::holds_alternative<app::Applied>(apply));
    CHECK(controller.seenInterface == "example");
    REQUIRE(controller.seenSettings);
    CHECK(controller.seenSettings->delay == 200ms);
    CHECK(controller.seenSettings->jitter == 300ms);

    controller.applyResult = app::NetworkError{app::NetworkErrorKind::Conflict, "foreign root"};
    const auto failed = app::dispatch(app::ApplyCommand{"example", {1ms, {}, {}}}, controller);
    REQUIRE(std::holds_alternative<app::NetworkError>(failed));
    CHECK(std::get<app::NetworkError>(failed).kind == app::NetworkErrorKind::Conflict);

}

TEST_CASE("Application forwards reset and propagates no-op and failure", "[application]")
{
    FakeController controller;
    const auto reset = app::dispatch(app::ResetCommand{"example"}, controller);
    REQUIRE(std::holds_alternative<app::ResetState>(reset));
    CHECK(std::get<app::ResetState>(reset) == app::ResetState::AlreadyInactive);
    CHECK(controller.seenInterface == "example");

    controller.resetResult = app::NetworkError{app::NetworkErrorKind::Unconfirmed, "removal not confirmed"};
    const auto failed = app::dispatch(app::ResetCommand{"example"}, controller);
    REQUIRE(std::holds_alternative<app::NetworkError>(failed));
    CHECK(std::get<app::NetworkError>(failed).kind == app::NetworkErrorKind::Unconfirmed);
}

TEST_CASE("Application forwards status and propagates backend errors", "[application]")
{
    FakeController controller;
    controller.result = app::NetworkStatus{app::QdiscIdentity{"netem", "1a:"}, app::ObservedEffects{"20ms", "0ms", "1%"}};
    const auto observed = app::dispatch(app::StatusCommand{"fixture0"}, controller);
    REQUIRE(std::holds_alternative<app::NetworkStatus>(observed));
    REQUIRE(std::get<app::NetworkStatus>(observed).effects);
    CHECK(std::get<app::NetworkStatus>(observed).effects->delay == "20ms");
    CHECK(controller.seenInterface == "fixture0");

    controller.result = app::NetworkError{app::NetworkErrorKind::Parse, "unexpected output"};
    const auto failed = app::dispatch(app::StatusCommand{"fixture0"}, controller);
    REQUIRE(std::holds_alternative<app::NetworkError>(failed));
    CHECK(std::get<app::NetworkError>(failed).kind == app::NetworkErrorKind::Parse);
}

TEST_CASE("Application returns the domain error instead of accepting invalid apply", "[application]")
{
    FakeController controller;
    const auto result = app::dispatch(app::ApplyCommand{"example", {0ms, 0ms, domain::PacketLoss{5, ""}}}, controller);
    REQUIRE(std::holds_alternative<domain::ValidationError>(result));
    CHECK(std::get<domain::ValidationError>(result) == domain::ValidationError::JitterRequiresDelay);
    CHECK_FALSE(controller.seenSettings);
}