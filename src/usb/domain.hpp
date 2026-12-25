// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#pragma once
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kw::usb {
enum class LinkSpeed { unknown, low, full, high, super, super_plus };
enum class ConnectorType { unknown, internal, usb_c, likely_usb_a };
struct ConfigurationPower { unsigned max_bus_milliamps; bool supports_self_power; };
std::optional<ConfigurationPower> configuration_power(std::span<const uint8_t>, uint8_t active, LinkSpeed);
struct Rate { double rx = 0, tx = 0; };
struct LinkUse { double percent; bool upper_bound; };
std::optional<LinkUse> link_use(LinkSpeed, Rate);

struct Location {
    uint32_t bus, device, function;
    std::vector<uint32_t> ports;
    auto operator<=>(const Location&) const = default;
};
struct Device {
    std::wstring instance, name, id, path, capability, port, speed;
    std::optional<Location> location;
    std::wstring prior_name, prior_id, prior_seen, companion_path;
    ConnectorType connector = ConnectorType::unknown;
    LinkSpeed link = LinkSpeed::unknown;
    bool failed = false, unidentified = false;
    std::optional<ConfigurationPower> power;
};
struct Transfer { uint64_t received = 0, sent = 0; };
std::optional<Rate> traffic_rate(Transfer before, Transfer after, double seconds);

struct PortAddress {
    std::wstring hub;
    unsigned port = 0;
    auto operator<=>(const PortAddress&) const = default;
};
struct PortObservation { PortAddress address; uint64_t last_seen; };
std::optional<size_t> last_recognised(const PortAddress&, const std::optional<PortAddress>& companion,
                                     uint64_t fault_time, std::span<const PortObservation>);
}
