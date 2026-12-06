#include "netchaos/application/Application.hpp"

#include <catch2/catch_test_macros.hpp>

namespace app = netchaos::application;
namespace domain = netchaos::domain;
using namespace std::chrono_literals;

TEST_CASE("Application reports that valid commands are not implemented", "[application]")
{
    const auto apply = app::dispatch(app::ApplyCommand{"example", {200ms, 300ms, std::nullopt}});
    REQUIRE(std::holds_alternative<app::NotImplemented>(apply));
    CHECK(std::get<app::NotImplemented>(apply).command == app::CommandKind::Apply);

    const auto status = app::dispatch(app::StatusCommand{"example"});
    REQUIRE(std::holds_alternative<app::NotImplemented>(status));
    CHECK(std::get<app::NotImplemented>(status).command == app::CommandKind::Status);

    const auto reset = app::dispatch(app::ResetCommand{"example"});
    REQUIRE(std::holds_alternative<app::NotImplemented>(reset));
    CHECK(std::get<app::NotImplemented>(reset).command == app::CommandKind::Reset);
}

TEST_CASE("Application returns the domain error instead of accepting invalid apply", "[application]")
{
    const auto result = app::dispatch(app::ApplyCommand{"example", {0ms, 0ms, domain::PacketLoss{5, ""}}});
    REQUIRE(std::holds_alternative<domain::ValidationError>(result));
    CHECK(std::get<domain::ValidationError>(result) == domain::ValidationError::JitterRequiresDelay);
}