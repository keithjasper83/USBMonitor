// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "presentation.hpp"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <string_view>

namespace kw::usb {
namespace {
std::optional<double> speed_value(const std::wstring& text) {
    wchar_t* end = nullptr;
    const double amount = std::wcstod(text.c_str(),&end);
    if (end == text.c_str()) return {};
    if (text.find(L"Gb/s") != text.npos) return amount * 1000;
    if (text.find(L"Mb/s") != text.npos) return amount;
    return {};
}

std::optional<double> usage_value(const Row& row) {
    if (row.history.empty() || !row.history.back()) return {};
    if (const auto use = link_use(row.device.link,*row.history.back())) return use->percent;
    return {};
}

std::optional<double> rate_value(const Row& row, bool receive) {
    if (row.history.empty() || !row.history.back()) return {};
    return receive ? row.history.back()->rx : row.history.back()->tx;
}

bool sorted_before(const Row& a, const Row& b, TableSort sort) {
    const auto ordered = [sort](const auto& x, const auto& y) { return sort.descending ? y < x : x < y; };
    const auto measured = [&ordered](const auto& x, const auto& y) {
        if (x.has_value() != y.has_value()) return x.has_value();
        return x && ordered(*x,*y);
    };
    const auto text = [sort](std::wstring_view x, std::wstring_view y) {
        if (sort.descending) std::swap(x,y);
        return std::ranges::lexicographical_compare(x,y,{},[](wchar_t c) { return std::towlower(c); },
                                                            [](wchar_t c) { return std::towlower(c); });
    };
    const auto& x = a.device;
    const auto& y = b.device;
    switch (sort.column) {
    case SortColumn::inventory: return false;
    case SortColumn::graph: return ordered(a.graph,b.graph);
    case SortColumn::device: return text(x.name,y.name);
    case SortColumn::instance: return text(x.instance,y.instance);
    case SortColumn::location:
        if (!x.location && !y.location) return text(x.path,y.path);
        return measured(x.location,y.location);
    case SortColumn::connector:
        if (x.connector == ConnectorType::unknown || y.connector == ConnectorType::unknown)
            return x.connector != ConnectorType::unknown;
        return text(connector_label(x.connector),connector_label(y.connector));
    case SortColumn::device_max: return measured(speed_value(x.capability),speed_value(y.capability));
    case SortColumn::port: return measured(speed_value(x.port),speed_value(y.port));
    case SortColumn::link:
        if (x.link == LinkSpeed::unknown || y.link == LinkSpeed::unknown) return x.link != LinkSpeed::unknown;
        return ordered(x.link,y.link);
    case SortColumn::bus_max:
        return measured(x.power ? std::optional(x.power->max_bus_milliamps) : std::nullopt,
                        y.power ? std::optional(y.power->max_bus_milliamps) : std::nullopt);
    case SortColumn::power:
        return measured(x.power ? std::optional(x.power->supports_self_power) : std::nullopt,
                        y.power ? std::optional(y.power->supports_self_power) : std::nullopt);
    case SortColumn::pd:
        return ordered(x.connector == ConnectorType::usb_c,y.connector == ConnectorType::usb_c);
    case SortColumn::use: return measured(usage_value(a),usage_value(b));
    case SortColumn::receive: return measured(rate_value(a,true),rate_value(b,true));
    case SortColumn::send: return measured(rate_value(a,false),rate_value(b,false));
    }
    return false;
}
}

void select_sort(TableSort& sort, SortColumn column) {
    sort = {column,sort.column == column && !sort.descending};
}

std::vector<size_t> row_order(std::span<const Row> rows, TableSort sort) {
    std::vector<size_t> order(rows.size());
    std::iota(order.begin(),order.end(),size_t{0});
    if (sort.column != SortColumn::inventory)
        std::ranges::stable_sort(order,[&](size_t a, size_t b) { return sorted_before(rows[a],rows[b],sort); });
    return order;
}

std::wstring format_rate(double rate) {
    if (rate < 1) return L"0 B/s";
    const wchar_t* unit = L"B/s";
    if (rate >= 1'000'000) { rate /= 1'000'000; unit = L"MB/s"; }
    else if (rate >= 1'000) { rate /= 1'000; unit = L"kB/s"; }
    std::wostringstream label;
    label << std::fixed << std::setprecision(rate < 100 && unit[0] != L'B' ? 1 : 0) << rate << L" " << unit;
    return label.str();
}

std::wstring format_link_use(LinkSpeed speed, const std::optional<Rate>& sample) {
    if (!sample) return L"—";
    const auto usage = link_use(speed,*sample);
    if (!usage) return L"—";
    if (usage->percent == 0) return L"0%";
    if (usage->percent < 0.01) return L"<0.01%";
    std::wostringstream label;
    if (usage->upper_bound) label << L"≤";
    const auto amount = usage->upper_bound ? std::ceil(usage->percent*100)/100 : usage->percent;
    label << std::fixed << std::setprecision(2) << amount << L"%";
    return label.str();
}

const wchar_t* connector_label(ConnectorType connector) {
    switch (connector) {
    case ConnectorType::internal: return L"Internal";
    case ConnectorType::usb_c: return L"USB-C";
    case ConnectorType::likely_usb_a: return L"Likely USB-A";
    case ConnectorType::unknown: return L"Unavailable";
    }
    return L"Unavailable";
}

std::wstring power_details(const Device& device) {
    if (!device.power) return L"USB power: configuration data unavailable";
    return L"USB power: " + std::to_wstring(device.power->max_bus_milliamps) + L" mA advertised max"
        + (device.power->supports_self_power ? L" · Self power supported" : L" · Bus powered");
}

std::array<std::wstring,3> socket_details(const Device& device) {
    std::array<std::wstring,3> lines{};
    if (!device.companion_path.empty()) lines[0] = L"Same socket on " + device.companion_path;
    if (device.unidentified) {
        lines[1] = device.prior_name.empty() ? L"No recognised device in Windows history for this socket" :
            L"Last recognised on this socket: " + device.prior_name + L" (" + device.prior_id + L")  ·  " + device.prior_seen;
        lines[2] = device.companion_path.empty() ? L"Use the controller and port path to narrow down the connection." :
            L"To locate it, try a known-good USB 3 device in empty sockets and watch for " + device.companion_path + L".";
    }
    return lines;
}

double graph_scale(const Row& row) {
    double scale = 100;
    for (auto sample : row.history) if (sample) scale = std::max({scale,sample->rx,sample->tx});
    return scale;
}
}
