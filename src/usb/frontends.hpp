// Copyright (c) 2026 Keith Jasper. SPDX-License-Identifier: MIT
#pragma once
#include <span>

namespace kw::usb {
int run_cli(std::span<wchar_t*> arguments);
int run_tui(std::span<wchar_t*> arguments);
int run_gui();
}
