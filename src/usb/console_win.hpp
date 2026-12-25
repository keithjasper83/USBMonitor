// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#pragma once
#include "presentation.hpp"
#define NOMINMAX
#include <windows.h>
#include <string_view>

namespace kw::usb {
inline std::optional<Rate> latest_rate(const Row& row) {
    return row.history.empty() ? std::nullopt : row.history.back();
}

// Native console writes use UTF-16. Redirected output uses UTF-8.
inline bool write_console(HANDLE output, std::wstring_view text) {
    DWORD mode = 0, written = 0;
    if (text.empty()) return true;
    const auto length = static_cast<int>(text.size());
    if (GetConsoleMode(output,&mode))
        return WriteConsoleW(output,text.data(),length,&written,nullptr) && written == text.size();
    const auto bytes = WideCharToMultiByte(CP_UTF8,0,text.data(),length,nullptr,0,nullptr,nullptr);
    if (bytes <= 0) return false;
    std::string utf8(bytes,'\0');
    if (!WideCharToMultiByte(CP_UTF8,0,text.data(),length,utf8.data(),bytes,nullptr,nullptr)) return false;
    return WriteFile(output,utf8.data(),static_cast<DWORD>(bytes),&written,nullptr) && written == utf8.size();
}

inline std::wstring traffic_error(unsigned long status) {
    if (status == ERROR_ACCESS_DENIED) return L"Live traffic requires an administrator terminal.";
    return L"USB traffic tracing unavailable (Windows error " + std::to_wstring(status) + L").";
}
}
