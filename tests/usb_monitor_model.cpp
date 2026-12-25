// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "presentation.hpp"
#include <cmath>
#include <iostream>
#include <string_view>

int main() {
    using namespace kw::usb;
    const auto high = link_use(LinkSpeed::high,{200'000,100'000});
    const auto super = link_use(LinkSpeed::super,{250'000'000,125'000'000});
    const auto plus = link_use(LinkSpeed::super_plus,{0,250'000'000});
    if (!high || std::abs(high->percent-0.5) > 0.00001 || high->upper_bound ||
        !super || super->percent != 40 || super->upper_bound ||
        !plus || plus->percent != 20 || !plus->upper_bound || link_use(LinkSpeed::unknown,{})) {
        std::cerr << "Incorrect negotiated link use\n";
        return 1;
    }
    const uint8_t config[]{9,2,32,0,1,3,0,0x80,50};
    const uint8_t self_powered[]{9,2,32,0,1,3,0,0xc0,0};
    const uint8_t malformed[]{9,2,8,0,1,3,0,0x80,50};
    const auto usb2_power = configuration_power(config,3,LinkSpeed::high);
    const auto usb3_power = configuration_power(config,3,LinkSpeed::super_plus);
    const auto local_power = configuration_power(self_powered,3,LinkSpeed::super);
    if (!usb2_power || usb2_power->max_bus_milliamps != 100 || usb2_power->supports_self_power ||
        !usb3_power || usb3_power->max_bus_milliamps != 400 ||
        !local_power || local_power->max_bus_milliamps != 0 || !local_power->supports_self_power ||
        configuration_power(config,1,LinkSpeed::high) || configuration_power(config,0,LinkSpeed::high) ||
        configuration_power(config,3,LinkSpeed::unknown) || configuration_power(malformed,3,LinkSpeed::high) ||
        configuration_power(std::span(config).first(8),3,LinkSpeed::high)) {
        std::cerr << "Incorrect active configuration power\n";
        return 1;
    }
    std::array<Row,4> sortable{};
    sortable[0].device.name = L"Zulu";
    sortable[1].device.name = L"alpha";
    sortable[2].device.name = L"Beta";
    sortable[3].device.name = L"ALPHA";
    sortable[1].device.power = usb2_power;
    sortable[2].device.power = usb3_power;
    sortable[3].device.power = local_power;
    sortable[1].device.port = L"480 Mb/s";
    sortable[2].device.port = L"5+ Gb/s";
    sortable[3].device.port = L"12 Mb/s";
    sortable[1].history = {Rate{200,700}};
    sortable[2].history = {Rate{100,900}};
    sortable[3].history = {Rate{100,100}};
    TableSort sort;
    select_sort(sort,SortColumn::device);
    const auto names_up = row_order(sortable,sort);
    select_sort(sort,SortColumn::device);
    if (names_up != std::vector<size_t>{1,3,2,0} || row_order(sortable,sort) != std::vector<size_t>{0,2,1,3} ||
        row_order(sortable,{SortColumn::bus_max,false}) != std::vector<size_t>{3,1,2,0} ||
        row_order(sortable,{SortColumn::port,true}) != std::vector<size_t>{2,1,3,0} ||
        row_order(sortable,{SortColumn::receive,true}) != std::vector<size_t>{1,2,3,0} ||
        row_order(sortable,{SortColumn::send,false}) != std::vector<size_t>{3,1,2,0}) {
        std::cerr << "Incorrect stable table sort or missing value order\n";
        return 1;
    }
    const PortAddress socket{L"CONTROLLER-A",8}, companion{L"CONTROLLER-A",3};
    const PortObservation history[]{{socket,10},{companion,15},{{L"CONTROLLER-B",8},16},{socket,40}};
    if (last_recognised(socket,companion,20,history) != 1 ||
        last_recognised(socket,std::nullopt,20,history) != 0 ||
        last_recognised(socket,companion,5,history)) {
        std::cerr << "Incorrect port history association\n";
        return 1;
    }
    MonitorModel model;
    Device device{};
    if (power_details(device) != L"USB power: configuration data unavailable") return 1;
    device.power = local_power;
    if (power_details(device) != L"USB power: 0 mA advertised max · Self power supported") return 1;
    if (std::wstring_view(connector_label(device.connector)) != L"Unavailable" ||
        std::wstring_view(connector_label(ConnectorType::likely_usb_a)) != L"Likely USB-A") {
        std::cerr << "Connector label lost its uncertainty\n";
        return 1;
    }
    device.instance = L"device";
    const Location location{1,0,0,{1}};
    device.location = location;
    device.link = LinkSpeed::high;
    model.refresh({device});
    model.set_graph(0, true);
    auto sample = [&](Transfer counters, unsigned long lost) {
        model.sample({{{location,counters}},lost},1);
        return model.rows().front().history.back();
    };
    if (sample({2,2},0) || !sample({3,4},0) || sample({4,5},1) || sample({0,0},1)) {
        std::cerr << "Missing sample or discontinuity was counted as traffic\n";
        return 1;
    }
    const auto resumed = sample({1,1},1);
    if (!resumed || resumed->rx != 1) return 1;
    model.refresh({device});
    if (!model.rows().front().graph || model.rows().front().history.size() != 5 || sample({10,10},0)) return 1;
    device.link = LinkSpeed::super;
    model.refresh({device});
    if (!model.rows().front().graph || !model.rows().front().history.empty()) return 1;
    for (size_t i = 0; i < 80; ++i) sample({i,i},0);
    return model.rows().front().history.size() == MonitorModel::history_length ? 0 : 1;
}
