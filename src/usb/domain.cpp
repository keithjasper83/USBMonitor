// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "domain.hpp"
#include <algorithm>
#include <cmath>

namespace kw::usb {
std::optional<ConfigurationPower> configuration_power(std::span<const uint8_t> descriptor,
                                                       uint8_t active, LinkSpeed speed) {
    // The nine-byte configuration header contains both power fields.
    if (descriptor.size() < 9 || descriptor[0] != 9 || descriptor[1] != 2 ||
        (descriptor[2] | (descriptor[3] << 8)) < 9 || !active || descriptor[5] != active ||
        !(descriptor[7] & 0x80) || speed == LinkSpeed::unknown) return {};
    const auto milliamps_per_unit = speed == LinkSpeed::super || speed == LinkSpeed::super_plus ? 8u : 2u;
    return ConfigurationPower{descriptor[8] * milliamps_per_unit, (descriptor[7] & 0x40) != 0};
}

std::optional<LinkUse> link_use(LinkSpeed speed, Rate rate) {
    if (!std::isfinite(rate.rx) || !std::isfinite(rate.tx) || rate.rx < 0 || rate.tx < 0) return {};
    const double shared = (rate.rx+rate.tx)*800;
    const double duplex = std::max(rate.rx,rate.tx)*800;
    switch (speed) {
    case LinkSpeed::low: return LinkUse{shared/1'500'000,false};
    case LinkSpeed::full: return LinkUse{shared/12'000'000,false};
    case LinkSpeed::high: return LinkUse{shared/480'000'000,false};
    case LinkSpeed::super: return LinkUse{duplex/5'000'000'000,false};
    case LinkSpeed::super_plus: return LinkUse{duplex/10'000'000'000,true};
    case LinkSpeed::unknown: return {};
    }
    return {};
}

std::optional<Rate> traffic_rate(Transfer before, Transfer after, double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0 || after.received < before.received || after.sent < before.sent)
        return {};
    return Rate{(after.received-before.received)/seconds,(after.sent-before.sent)/seconds};
}

std::optional<size_t> last_recognised(const PortAddress& port, const std::optional<PortAddress>& companion,
                                     uint64_t fault_time, std::span<const PortObservation> history) {
    if (port.hub.empty() || !port.port) return {};
    uint64_t latest = 0;
    std::optional<size_t> best;
    for (size_t index = 0; index < history.size(); ++index) {
        const auto& observation = history[index];
        if (observation.address.hub.empty() || !observation.address.port ||
            (observation.address != port && observation.address != companion) ||
            observation.last_seen <= latest || (fault_time && observation.last_seen > fault_time)) continue;
        latest = observation.last_seen;
        best = index;
    }
    return best;
}
}
