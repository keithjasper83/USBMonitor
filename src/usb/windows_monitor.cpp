// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "windows.hpp"

namespace kw::usb {
void WindowsMonitor::refresh() {
    traffic_.reset();
    model_.refresh(inventory());
    traffic_ = std::make_unique<Traffic>();
    previous_ = Clock::now();
}

void WindowsMonitor::sample() {
    const auto now = Clock::now();
    model_.sample(traffic_ ? traffic_->snapshot() : TrafficSnapshot{},
                  std::chrono::duration<double>(now-previous_).count());
    previous_ = now;
}

unsigned long WindowsMonitor::status() const {
    return traffic_ ? traffic_->status() : 0;
}
}
