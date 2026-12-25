// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#pragma once
#include "monitor.hpp"
#include <array>

namespace kw::usb {
enum class SortColumn { inventory, graph, device, instance, location, connector, device_max, port, link,
                        bus_max, power, pd, use, receive, send };
struct TableSort { SortColumn column = SortColumn::inventory; bool descending = false; };
void select_sort(TableSort&, SortColumn);
std::vector<size_t> row_order(std::span<const Row>, TableSort);
std::wstring format_rate(double bytes_per_second);
std::wstring format_link_use(LinkSpeed, const std::optional<Rate>&);
const wchar_t* connector_label(ConnectorType);
std::wstring power_details(const Device&);
std::array<std::wstring,3> socket_details(const Device&);
double graph_scale(const Row&);
}
