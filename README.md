# USB Monitor for Windows

**See what your USB ports are doing.** Compare the speed a device advertises, what its port supports, what Windows negotiated, and how much data is moving. USB Monitor brings those signals together in a Windows desktop app, an interactive terminal, and a scriptable CLI.

[Download v1.0.0 for Windows 11 x64](https://github.com/keithjasper83/USBMonitor/releases/tag/v1.0.0) · [Product website](https://keithjasper83.github.io/USBMonitorWebsite/) · [User guide](docs/USER_GUIDE.md) · [Contribute](CONTRIBUTING.md)

[![USB Monitor in Windows showing connected devices, negotiated speeds, and power columns](https://keithjasper83.github.io/USBMonitorWebsite/assets/windows.webp)](https://keithjasper83.github.io/USBMonitorWebsite/#interfaces)

## Why it exists

A USB-C connector, a high-speed device rating, and a fast negotiated link are three different things. If an SSD, hub, dock, or capture device underperforms, USB Monitor shows the numbers you can compare after changing a port or cable. The live graph helps you see whether the bottleneck coincides with actual traffic.

- **Windows desktop** · A sortable device table, negotiated speeds, estimated connector types, 60-second RX/TX graphs, and advertised maximum bus current.
- **Terminal UI** · A bordered table, visible selection and sort direction, keyboard controls, device details, and traffic graphs.
- **Command line** · Stable UTF-8 TSV inventory and traffic samples, configurable sort columns, and per-device details.
- **Windows-native data** · USB topology and configuration from the Windows USB stack. Traffic uses completed-request byte counts without requesting packet payloads.

## Get started

The v1.0.0 package targets **Windows 11 24H2 or later, x64**. Download and extract the whole ZIP. Keep the included runtime files next to `usb-monitor.exe`. Double-click the executable for the desktop UI, or run these from a terminal in the extracted folder.

```powershell
.\usb-monitor.exe /GUI
.\usb-monitor.exe /TUI
.\usb-monitor.exe /CLI list --sort link --desc
.\usb-monitor.exe /CLI details 'INSTANCE_ID_FROM_LIST'
.\usb-monitor.exe /CLI watch --samples 5 --sort receive --desc
```

Click a desktop column heading to sort, and click again to reverse the direction. In the TUI, **↑/↓** selects a device, **←/→** changes the sort column, **S** flips the direction, **Space** toggles the graph, and **Enter** opens device details.

## What the figures mean

**Link use** is measured USB payload relative to the negotiated data link. USB 2 combines the two directions. SuperSpeed uses the busier direction. A **≤** marks an upper-bound estimate when Windows reports a minimum speed class. Devices without trace coverage show unavailable rates. Windows may require administrator access for live counters.

**Bus max (mA)** is the active USB configuration’s advertised maximum bus current. The power column also indicates self-power capability. The Windows hub query does not supply live electrical readings or negotiated USB-C Power Delivery contracts.

See the [user guide](docs/USER_GUIDE.md) for command syntax, troubleshooting workflows, graphs, power, and interpretation. The [website comparison](https://keithjasper83.github.io/USBMonitorWebsite/#comparison) explains where USB Monitor fits alongside USBView, USBTreeView, USBDeview, and protocol analyzers.

## Build from source

Use a Visual Studio C++ developer shell with the Windows SDK and NuGet restore available.

```powershell
msbuild src/usb/UsbMonitor.WinUI.vcxproj /restore /p:Configuration=Release /p:Platform=x64
.\build-usb-monitor-winui\x64\Release\usb-monitor.exe /GUI
```

The CMake build provides the Win32 frontend and portable model tests. Live USB inventory and activity require Windows.

```powershell
cmake -S . -B build-usb -DBUILD_TESTING=ON
cmake --build build-usb --config Release
ctest --test-dir build-usb -C Release --output-on-failure
```

## Roadmap and license

The [roadmap](https://keithjasper83.github.io/USBMonitorWebsite/#roadmap) covers proposed snapshot comparison, filtering, and broader hardware coverage. Issues and source contributions are welcome. USB Monitor is [MIT licensed](LICENSE). See [third-party notices](THIRD_PARTY_NOTICES) for its Windows runtime dependencies.
