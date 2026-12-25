// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "console_win.hpp"
#include "frontends.hpp"
#include "windows.hpp"
#include <algorithm>
#include <atomic>
#include <thread>

namespace {
using namespace kw::usb;
using namespace std::chrono_literals;
constexpr auto help = LR"(usb-monitor [/CLI] [list | details INSTANCE | watch [--samples N]] [--sort COLUMN] [--desc]
usb-monitor /TUI | /GUI

  list                List connected USB devices as UTF-8 TSV.
  details INSTANCE    Show socket details, advertised USB power, and history.
  watch --samples N   Print one-second traffic samples as TSV (default 10, max 3600).
                      Run from an administrator terminal if Windows denies tracing.
  --sort COLUMN       List: device, instance, location, connector, device-max, port, link.
                      Watch (within each sample): device, instance, use, receive, send.
  --desc              Reverse the selected sort. Missing values stay last.
)";

bool print(std::wstring_view text) { return write_console(GetStdHandle(STD_OUTPUT_HANDLE),text); }
void error(std::wstring_view text) { write_console(GetStdHandle(STD_ERROR_HANDLE),text); }

std::wstring tsv(std::initializer_list<std::wstring_view> fields) {
    std::wstring line;
    std::wstring_view separator;
    for (auto field : fields) {
        line += separator;
        separator = L"\t";
        for (const auto ch : field) line += ch < L' ' ? L' ' : ch;
    }
    line += L'\n';
    return line;
}

int details(std::wstring_view instance) {
    const auto devices = inventory();
    const auto found = std::ranges::find(devices,instance,&Device::instance);
    if (found == devices.end()) {
        error(L"No connected device matches that instance ID. Use list to find the ID.\n");
        return 1;
    }
    std::wstring text = found->name + L"\nInstance: " + found->instance + L"\nLocation: " + found->path +
        L"\nEstimated port type: " + connector_label(found->connector) + L"\n";
    text += power_details(*found) + L"\n";
    const auto lines = socket_details(*found);
    for (const auto& line : lines) if (!line.empty()) text += line + L"\n";
    if (found->prior_name.empty() && !found->unidentified) text += L"No recorded socket history for this device.\n";
    return print(text) ? 0 : 1;
}

int list(TableSort sort) {
    if (!print(L"Device\tInstance\tLocation\tEst. port type\tDevice max\tPort speed\tLink\n")) return 1;
    MonitorModel model;
    model.refresh(inventory());
    for (const auto index : row_order(model.rows(),sort)) {
        const auto& device = model.rows()[index].device;
        if (!print(tsv({device.name,device.instance,device.path,connector_label(device.connector),
                        device.capability,device.port,device.speed}))) return 1;
    }
    return 0;
}

std::atomic_bool interrupted = false;

BOOL WINAPI interrupt(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    interrupted = true;
    return TRUE;
}

struct WatchSignals {
    bool active = SetConsoleCtrlHandler(interrupt,TRUE) != FALSE;
    ~WatchSignals() { if (active) SetConsoleCtrlHandler(interrupt,FALSE); }
};

int watch(int count, TableSort sort) {
    WatchSignals signals;
    if (!signals.active) { error(L"Cannot install console signal handler.\n"); return 1; }
    WindowsMonitor monitor;
    monitor.refresh();
    if (const auto status = monitor.status()) {
        error(traffic_error(status) + L"\n");
        return 1;
    }
    if (!print(L"Sample\tDevice\tInstance\tLink use\tReceive B/s\tSend B/s\n")) return 1;
    // Give the trace a full interval to discover existing endpoint addresses before baselining.
    std::this_thread::sleep_for(1s);
    if (interrupted) return 130;
    monitor.sample();
    for (int n = 1; n <= count; ++n) {
        std::this_thread::sleep_for(1s);
        if (interrupted) return 130;
        if (const auto status = monitor.status()) {
            error(traffic_error(status) + L"\n");
            return 1;
        }
        monitor.sample();
        const auto sample_number = std::to_wstring(n);
        const auto& rows = monitor.model().rows();
        for (const auto index : row_order(rows,sort)) {
            const auto& row = rows[index];
            const auto measured = latest_rate(row);
            if (!print(tsv({sample_number,row.device.name,row.device.instance,format_link_use(row.device.link,measured),
                            measured ? std::to_wstring(measured->rx) : L"",
                            measured ? std::to_wstring(measured->tx) : L""}))) return 1;
        }
    }
    if (monitor.model().lost_events()) error(L"Windows dropped USB trace events. Affected rates are blank.\n");
    return 0;
}

std::optional<SortColumn> sort_column(std::wstring_view name, bool watching) {
    if (name == L"device") return SortColumn::device;
    if (name == L"instance") return SortColumn::instance;
    if (watching) {
        if (name == L"use") return SortColumn::use;
        if (name == L"receive") return SortColumn::receive;
        if (name == L"send") return SortColumn::send;
    } else {
        if (name == L"location") return SortColumn::location;
        if (name == L"connector") return SortColumn::connector;
        if (name == L"device-max") return SortColumn::device_max;
        if (name == L"port") return SortColumn::port;
        if (name == L"link") return SortColumn::link;
    }
    return {};
}

int print_table(std::span<wchar_t*> options, bool watching) {
    TableSort sort;
    std::optional<int> count;
    for (size_t i = 0; i < options.size(); ++i) {
        const std::wstring_view option = options[i];
        if (option == L"--desc" && !sort.descending) sort.descending = true;
        else if (option == L"--sort" && sort.column == SortColumn::inventory && i+1 < options.size()) {
            const auto column = sort_column(options[++i],watching);
            if (!column) return 2;
            sort.column = *column;
        } else if (option == L"--samples" && watching && !count && i+1 < options.size()) {
            const std::wstring_view digits = options[++i];
            if (digits.empty() || digits.size() > 4 || digits.find_first_not_of(L"0123456789") != digits.npos) return 2;
            count = std::stoi(std::wstring(digits));
            if (*count < 1 || *count > 3600) return 2;
        } else return 2;
    }
    if (sort.descending && sort.column == SortColumn::inventory) return 2;
    return watching ? watch(count.value_or(10),sort) : list(sort);
}
}

int kw::usb::run_cli(std::span<wchar_t*> arguments) {
    const std::wstring_view command = arguments.empty() ? L"list" : arguments.front();
    if ((command == L"--help" || command == L"-h") && arguments.size() == 1) return print(help) ? 0 : 1;
    if (arguments.empty()) return list({});
    if (command == L"details" && arguments.size() == 2) return details(arguments[1]);
    if (command == L"list" || command == L"watch") {
        const auto result = print_table(arguments.subspan(1),command == L"watch");
        if (result != 2) return result;
    }
    error(help);
    return 2;
}
