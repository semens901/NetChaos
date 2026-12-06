#include "netchaos/domain/Validation.hpp"

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>

namespace domain = netchaos::domain;
using namespace std::chrono_literals;

TEST_CASE("Domain enforces inclusive duration limits and exclusive loss limit", "[domain]")
{
    using Error = domain::ValidationError;
    CHECK_FALSE(domain::validate({1ms, 0ms, domain::PacketLoss{0, ""}}));
    CHECK_FALSE(domain::validate({60s, 60000ms, domain::PacketLoss{99, "999999999999999999"}}));
    CHECK_FALSE(domain::validate({1ms, 60s, std::nullopt}));
    CHECK(domain::validate({-1ms, std::nullopt, std::nullopt}) == Error::DelayOutOfRange);
    CHECK(domain::validate({61s, std::nullopt, std::nullopt}) == Error::DelayOutOfRange);
    CHECK(domain::validate({1ms, -1ms, std::nullopt}) == Error::JitterOutOfRange);
    CHECK(domain::validate({1ms, 60001ms, std::nullopt}) == Error::JitterOutOfRange);
    CHECK(domain::validate({1ms, std::nullopt, domain::PacketLoss{100, ""}}) == Error::LossOutOfRange);
    CHECK(domain::validate({1ms, std::nullopt, domain::PacketLoss{101, "42"}}) == Error::LossOutOfRange);
}

TEST_CASE("Validated settings reject malformed fractional digits from non-CLI callers", "[domain]")
{
    const auto invalid = domain::ValidatedNetworkSettings::from({1ms, {}, domain::PacketLoss{5, "1%"}});
    REQUIRE(std::holds_alternative<domain::ValidationError>(invalid));
    CHECK(std::get<domain::ValidationError>(invalid) == domain::ValidationError::InvalidLossDigits);
}

TEST_CASE("Domain checks combinations of omitted, zero and positive effects", "[domain]")
{
    using Error = domain::ValidationError;
    for (const auto delay : {std::optional<domain::Delay>{}, std::optional{0ms}, std::optional{200ms}}) {
        for (const auto jitter : {std::optional<domain::Jitter>{}, std::optional{0ms},
                                  std::optional{50ms}, std::optional{300ms}}) {
            for (const auto* fraction : {static_cast<const char*>(nullptr), "000", "00000000000000000001"}) {
                const auto loss = fraction ? std::optional{domain::PacketLoss{0, fraction}} : std::nullopt;
                CAPTURE(delay ? delay->count() : -1, jitter ? jitter->count() : -1, fraction ? fraction : "absent");
                const auto result = domain::validate({delay, jitter, loss});
                if (jitter && delay != 200ms) {
                    CHECK(result == Error::JitterRequiresDelay);
                } else if (delay != 200ms && (!loss || loss->fractionalDigits == "000")) {
                    CHECK(result == Error::NoPositiveEffect);
                } else {
                    CHECK_FALSE(result);
                }
            }
        }
    }
    CHECK_FALSE(domain::validate({std::nullopt, std::nullopt, domain::PacketLoss{5, ""}}));
}