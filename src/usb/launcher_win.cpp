// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#include "console_win.hpp"
#include "frontends.hpp"
#include <array>
#include <cwchar>

namespace {
using namespace kw::usb;

bool redirected(HANDLE handle) {
    const auto type = GetFileType(handle);
    return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
}

bool join_parent_console() {
    DWORD process = 0;
    if (GetConsoleProcessList(&process,1)) return true;
    constexpr std::array<DWORD,3> stream_ids{STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE};
    std::array<HANDLE,3> streams{};
    for (size_t i = 0; i < streams.size(); ++i) streams[i] = GetStdHandle(stream_ids[i]);
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return false;
    for (size_t i = 0; i < streams.size(); ++i)
        if (redirected(streams[i])) SetStdHandle(stream_ids[i],streams[i]);
    return true;
}
}

int wmain(int argc, wchar_t** argv) {
    auto arguments = std::span(argv,static_cast<size_t>(argc)).subspan(1);
    if (!arguments.empty() && _wcsicmp(arguments.front(),L"/GUI") == 0) {
        if (arguments.size() == 1) return run_gui();
        write_console(GetStdHandle(STD_ERROR_HANDLE),L"Usage: usb-monitor /GUI\n");
        return 2;
    }

    const bool tui = !arguments.empty() && _wcsicmp(arguments.front(),L"/TUI") == 0;
    const bool explicit_cli = !arguments.empty() && _wcsicmp(arguments.front(),L"/CLI") == 0;
    if (tui || explicit_cli) arguments = arguments.subspan(1);
    const bool has_console = join_parent_console();
    const bool has_output = redirected(GetStdHandle(STD_OUTPUT_HANDLE));
    if (!has_console && !has_output) {
        if (!tui && !explicit_cli && arguments.empty()) return run_gui();
        if (!AllocConsole()) return 1;
    }
    return tui ? run_tui(arguments) : run_cli(arguments);
}
