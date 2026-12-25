// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "monitor.hpp"
#include <algorithm>

namespace kw::usb {
void MonitorModel::refresh(std::vector<Device> devices) {
    std::vector<Row> updated;
    updated.reserve(devices.size());
    for (auto& device : devices) {
        auto previous = std::ranges::find_if(rows_,[&](const Row& row) { return row.device.instance == device.instance; });
        Row row{};
        row.device = std::move(device);
        if (previous != rows_.end()) {
            row.graph = previous->graph;
            if (previous->device.location == row.device.location && previous->device.link == row.device.link)
                row.history = std::move(previous->history);
        }
        updated.push_back(std::move(row));
    }
    rows_ = std::move(updated);
    lost_events_ = 0;
}

void MonitorModel::sample(const TrafficSnapshot& snapshot, double elapsed_seconds) {
    for (auto& row : rows_) {
        const auto it = row.device.location ? snapshot.counters.find(*row.device.location) : snapshot.counters.end();
        const auto current = it == snapshot.counters.end() ? std::nullopt : std::optional<Transfer>(it->second);
        std::optional<Rate> rate;
        if (current && row.previous && snapshot.lost_events == lost_events_)
            rate = traffic_rate(*row.previous,*current,elapsed_seconds);
        row.previous = current;
        if (row.history.size() == history_length) row.history.pop_front();
        row.history.push_back(rate);
    }
    lost_events_ = snapshot.lost_events;
}

void MonitorModel::set_graph(size_t row, bool enabled) {
    if (row < rows_.size()) rows_[row].graph = enabled;
}
}
