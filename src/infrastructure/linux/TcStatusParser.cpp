#include "netchaos/infrastructure/TcStatusParser.hpp"

#include "netchaos/infrastructure/TcCommandBuilder.hpp"

#include <charconv>
#include <utility>
#include <vector>

namespace netchaos::infrastructure {
namespace {

using application::NetworkError;
using application::NetworkErrorKind;

std::vector<std::string_view> words(std::string_view line)
{
    std::vector<std::string_view> result;
    while (true) {
        const auto first = line.find_first_not_of(" \t\r");
        if (first == std::string_view::npos) {
            return result;
        }
        line.remove_prefix(first);
        const auto end = line.find_first_of(" \t\r");
        result.push_back(line.substr(0, end));
        if (end == std::string_view::npos) {
            return result;
        }
        line.remove_prefix(end);
    }
}

bool hexWord(std::string_view word)
{
    return !word.empty() && word.size() <= 4 &&
        word.find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos;
}

bool decimal(std::string_view word, bool exponent = false)
{
    const auto first = word.find_first_not_of("0123456789");
    if (first == 0) {
        return false;
    }
    if (first == std::string_view::npos) {
        return !word.empty();
    }
    word.remove_prefix(first);
    if (word.front() == '.') {
        word.remove_prefix(1);
        const auto end = word.find_first_not_of("0123456789");
        if (word.empty() || end == 0) {
            return false;
        }
        if (end == std::string_view::npos) {
            return true;
        }
        word.remove_prefix(end);
    }
    if (!exponent || (word.front() != 'e' && word.front() != 'E')) {
        return false;
    }
    word.remove_prefix(1);
    if (!word.empty() && (word.front() == '+' || word.front() == '-')) {
        word.remove_prefix(1);
    }
    return !word.empty() && word.find_first_not_of("0123456789") == std::string_view::npos;
}

bool duration(std::string_view word)
{
    const auto unit = word.find_first_not_of("0123456789.");
    if (unit == std::string_view::npos || !decimal(word.substr(0, unit))) {
        return false;
    }
    const auto suffix = word.substr(unit);
    return suffix == "ns" || suffix == "us" || suffix == "ms" || suffix == "s";
}

bool percent(std::string_view word)
{
    return !word.empty() && word.back() == '%' && decimal(word.substr(0, word.size() - 1), true);
}

bool unsignedNumber(std::string_view word)
{
    return !word.empty() && word.find_first_not_of("0123456789") == std::string_view::npos;
}

bool implicitDefaultRoot(const std::vector<std::string_view>& row)
{
    // Recognize only known kernel defaults, never a queue with an explicit handle.
    const auto kind = row[1];
    if (kind != "noqueue" && kind != "pfifo_fast" && kind != "fq_codel" && kind != "fq") {
        return false;
    }
    for (std::size_t i = 4; i < row.size(); ++i) {
        if (row[i] == "ingress_block" || row[i] == "egress_block" || row[i] == "offloaded") {
            return false;
        }
    }
    return true;
}

std::optional<application::ObservedEffects> parseNetem(const std::vector<std::string_view>& row)
{
    application::ObservedEffects effects;
    bool sawLimit = false;
    bool sawDelay = false;
    bool sawLoss = false;
    bool sawSeed = false;
    bool sawRefcount = false;
    for (std::size_t i = 4; i < row.size();) {
        const auto key = row[i++];
        if (i == row.size()) {
            return std::nullopt;
        }
        auto value = row[i++];
        if (key == "limit" && !sawLimit) {
            sawLimit = true;
            if (!value.empty() && value.back() == 'p') {
                value.remove_suffix(1);
            }
            if (!unsignedNumber(value)) {
                return std::nullopt;
            }
        } else if (key == "refcnt" && !sawRefcount && unsignedNumber(value)) {
            sawRefcount = true;
        } else if (key == "seed" && !sawSeed && unsignedNumber(value)) {
            sawSeed = true;
        } else if (key == "delay" && !sawDelay && duration(value)) {
            sawDelay = true;
            effects.delay = value;
            if (i < row.size() && duration(row[i])) {
                effects.jitter = row[i++];
            }
        } else if (key == "loss" && !sawLoss && percent(value)) {
            sawLoss = true;
            effects.loss = value;
        } else {
            // Correlation, blocks and effects outside the MVP are not safe to interpret as ours.
            return std::nullopt;
        }
    }
    if (!sawLimit || (!sawDelay && !sawLoss)) {
        return std::nullopt;
    }
    return effects;
}

std::string canonicalHandle(std::string_view major)
{
    unsigned value = 0;
    std::from_chars(major.data(), major.data() + major.size(), value, 16);
    char buffer[4];
    const auto end = std::to_chars(buffer, buffer + sizeof buffer, value, 16).ptr;
    return std::string(buffer, end) + ':';
}

} // namespace

SnapshotResult parseTcQdisc(std::string_view output)
{
    QdiscSnapshot snapshot;
    bool sawChild = false;
    while (!output.empty()) {
        const auto newline = output.find('\n');
        const auto row = words(output.substr(0, newline));
        output.remove_prefix(newline == std::string_view::npos ? output.size() : newline + 1);
        if (row.empty()) {
            continue;
        }
        if (newline == std::string_view::npos) {
            return NetworkError{NetworkErrorKind::Parse, "unterminated tc qdisc record"};
        }
        if (row.size() < 4 || row[0] != "qdisc" || row[1].empty() ||
            row[1].find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
                std::string_view::npos ||
            row[2].empty() || row[2].back() != ':' || !hexWord(row[2].substr(0, row[2].size() - 1))) {
            return NetworkError{NetworkErrorKind::Parse, "unrecognized tc qdisc record"};
        }
        auto handle = canonicalHandle(row[2].substr(0, row[2].size() - 1));
        if ((row[1] == "ingress" || row[1] == "clsact") && row[3] == "ingress" && handle == "ffff:") {
            snapshot.hasOtherQueues = true;
            continue;
        }
        if (row[3] == "parent" && row.size() >= 5) {
            const auto colon = row[4].find(':');
            if (colon == std::string_view::npos || !hexWord(row[4].substr(0, colon)) ||
                (!row[4].substr(colon + 1).empty() && !hexWord(row[4].substr(colon + 1)))) {
                return NetworkError{NetworkErrorKind::Parse, "unrecognized tc qdisc parent"};
            }
            if (handle == netChaosQdiscHandle) {
                return NetworkError{NetworkErrorKind::Conflict, "reserved handle 1a: is attached below another queue"};
            }
            sawChild = sawChild || (row[1] != "ingress" && row[1] != "clsact");
            snapshot.hasOtherQueues = true;
            continue;
        }
        if (row[3] != "root" || snapshot.status.root) {
            return NetworkError{NetworkErrorKind::Parse, "ambiguous tc qdisc root or unrecognized attachment"};
        }
        if (handle == netChaosQdiscHandle) {
            if (row[1] != "netem") {
                return NetworkError{NetworkErrorKind::Conflict, "reserved root handle 1a: has a different qdisc type"};
            }
            snapshot.status.effects = parseNetem(row);
            if (!snapshot.status.effects) {
                return NetworkError{NetworkErrorKind::Parse, "unsupported netem 1a: options in tc output"};
            }
        }
        snapshot.isDefaultRoot = handle == "0:" && implicitDefaultRoot(row);
        snapshot.status.root = application::QdiscIdentity{std::string(row[1]), std::move(handle)};
    }
    if (sawChild && !snapshot.status.root) {
        return NetworkError{NetworkErrorKind::Parse, "tc listed a child qdisc without a root"};
    }
    return snapshot;
}

} // namespace netchaos::infrastructure