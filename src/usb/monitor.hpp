// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#pragma once
#include "domain.hpp"
#include <deque>
#include <map>

namespace kw::usb {
struct TrafficSnapshot {
    std::map<Location,Transfer> counters;
    unsigned long lost_events = 0;
};

struct Row {
    Device device;
    std::optional<Transfer> previous;
    std::deque<std::optional<Rate>> history;
    bool graph = false;
};

class MonitorModel {
public:
    static constexpr size_t history_length = 60;
    void refresh(std::vector<Device>);
    void sample(const TrafficSnapshot&, double elapsed_seconds);
    void set_graph(size_t row, bool enabled);
    unsigned long lost_events() const { return lost_events_; }
    const std::vector<Row>& rows() const { return rows_; }
private:
    std::vector<Row> rows_;
    unsigned long lost_events_ = 0;
};
}
