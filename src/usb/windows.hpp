// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#pragma once
#include "monitor.hpp"
#include <chrono>
#include <memory>

namespace kw::usb {
std::vector<Device> inventory(bool include_past_faults = false);

class Traffic {
    struct Trace;
    std::unique_ptr<Trace> trace_;
public:
    Traffic();
    ~Traffic();
    Traffic(const Traffic&) = delete;
    unsigned long status() const;
    TrafficSnapshot snapshot() const;
};

class WindowsMonitor {
public:
    void refresh();
    void sample();
    unsigned long status() const;
    MonitorModel& model() { return model_; }
    const MonitorModel& model() const { return model_; }
private:
    using Clock = std::chrono::steady_clock;
    MonitorModel model_;
    std::unique_ptr<Traffic> traffic_;
    Clock::time_point previous_ = Clock::now();
};
}
