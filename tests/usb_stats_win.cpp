// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "presentation.hpp"
#include "windows.hpp"
#include <cmath>
#include <iostream>
#include <set>
#include <string_view>
#include <thread>

int main(int argc, char** argv) {
    using namespace kw::usb;
    using namespace std::chrono_literals;
    const bool past_faults = argc == 2 && std::string_view(argv[1]) == "--past-faults";
    const auto entries = inventory(past_faults);
    std::set<std::wstring> ids;
    for (const auto& entry : entries) {
        if (!ids.insert(entry.instance).second || entry.path.empty() || entry.capability.empty() ||
            entry.port.empty() || entry.speed.empty()) {
            std::cerr << "Invalid physical USB inventory row\n";
            return 1;
        }
        std::wcout << entry.name << L" | " << entry.id << L" | " << entry.path << L" | " << entry.capability
                   << L" | " << entry.port << L" | " << entry.speed << L'\n';
        if (!entry.prior_name.empty()) {
            if (!entry.unidentified || entry.prior_id.empty() || entry.prior_seen.empty()) return 1;
            std::wcout << L"  Last recognised: " << entry.prior_name << L" (" << entry.prior_id << L") "
                       << entry.prior_seen << L'\n';
        }
        if (entry.unidentified)
            std::wcout << L"  Connector: " << connector_label(entry.connector) << L"; companion: " << entry.companion_path << L'\n';
    }
    if (argc != 2 || std::string_view(argv[1]) != "--observe") return 0;
    Traffic traffic;
    if (traffic.status() != 0) {
        std::cerr << "Windows trace unavailable: " << traffic.status() << '\n';
        return 1;
    }
    std::this_thread::sleep_for(6s);
    const auto snapshot = traffic.snapshot();
    size_t mapped = 0, active = 0;
    for (const auto& entry : entries) {
        auto count = entry.location ? snapshot.counters.find(*entry.location) : snapshot.counters.end();
        if (count == snapshot.counters.end()) continue;
        ++mapped;
        if (count->second.received || count->second.sent) {
            std::wcout << L"Observed " << entry.name << L": " << count->second.received << L" B RX, "
                       << count->second.sent << L" B TX\n";
            ++active;
        }
    }
    std::cout << "Devices " << entries.size() << ", mapped " << mapped << ", active " << active
              << ", lost trace events " << snapshot.lost_events << '\n';
    return mapped ? 0 : 1;
}
