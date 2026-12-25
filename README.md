# USB Monitor for Windows

**See what your USB ports are doing.** Compare the speed a device advertises, what its port supports, what Windows negotiated, and how much data is moving. USB Monitor brings those signals together in a Windows desktop app, an interactive terminal, and a scriptable CLI.

[Download v1.0.0 for Windows 11](https://github.com/keithjasper83/USBMonitor/releases/tag/v1.0.0) · [Product website](https://usbmonitor.kjdev.uk/) · [User guide](docs/USER_GUIDE.md) · [Contribute](CONTRIBUTING.md)

[![USB Monitor in Windows showing connected devices, negotiated speeds, and power columns](https://usbmonitor.kjdev.uk/assets/windows.webp)](https://usbmonitor.kjdev.uk/#interfaces)

## Why it exists

A USB-C connector, a high-speed device rating, and a fast negotiated link are three different things. If an SSD, hub, dock, or capture device underperforms, USB Monitor shows the numbers you can compare after changing a port or cable. The live graph helps you see whether the bottleneck coincides with actual traffic.

- **Windows desktop** · A sortable device table, negotiated speeds, estimated connector types, 60-second RX/TX graphs, and advertised maximum bus current.
- **Terminal UI** · A bordered table, visible selection and sort direction, keyboard controls, device details, and traffic graphs.
- **Command line** · Stable UTF-8 TSV inventory and traffic samples, configurable sort columns, and per-device details.
- **Windows-native data** · USB topology and configuration from the Windows USB stack. Traffic uses completed-request byte counts without requesting packet payloads.

## Get started

USB Monitor targets **Windows 11 24H2 or later**. Choose the [x64 MSI](https://github.com/keithjasper83/USBMonitor/releases/download/v1.0.0/USBMonitor-1.0.0-windows-x64.msi) for Intel or AMD PCs, or the [ARM64 MSI](https://github.com/keithjasper83/USBMonitor/releases/download/v1.0.0/USBMonitor-1.0.0-windows-arm64.msi) for Windows on Arm. The ARM64 installer is cross-built and has yet to be run on Arm hardware.

The MSI requires administrator approval. It installs to `%ProgramFiles%\USB Monitor` by default, creates a Start menu shortcut, and appends the install folder to the system PATH. Open a new terminal afterwards. The [portable x64 ZIP](https://github.com/keithjasper83/USBMonitor/releases/download/v1.0.0/USBMonitor-1.0.0-windows-x64.zip) can be extracted anywhere writable. Keep its files together and run from the extracted folder or add that folder to PATH yourself.

```powershell
usb-monitor /GUI
usb-monitor /TUI
usb-monitor /CLI list --sort link --desc
usb-monitor /CLI details 'INSTANCE_ID_FROM_LIST'
usb-monitor /CLI watch --samples 5 --sort receive --desc
```

Click a desktop column heading to sort, and click again to reverse the direction. In the TUI, **↑/↓** selects a device, **←/→** changes the sort column, **S** flips the direction, **Space** toggles the graph, and **Enter** opens device details.

## What the figures mean

**Link use** is measured USB payload relative to the negotiated data link. USB 2 combines the two directions. SuperSpeed uses the busier direction. A **≤** marks an upper-bound estimate when Windows reports a minimum speed class. Devices without trace coverage show unavailable rates. Windows may require administrator access for live counters.

**Bus max (mA)** is the active USB configuration’s advertised maximum bus current. The power column also indicates self-power capability. The Windows hub query does not supply live electrical readings or negotiated USB-C Power Delivery contracts.

See the [user guide](docs/USER_GUIDE.md) for command syntax, troubleshooting workflows, graphs, power, and interpretation. The [website comparison](https://usbmonitor.kjdev.uk/#comparison) explains where USB Monitor fits alongside USBView, USBTreeView, USBDeview, and protocol analyzers.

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

For an ARM64 build from x64 Windows, install Visual Studio’s C++ ARM64 build tools and use `/p:Platform=ARM64` with an installed ARM64-capable toolset. See [installer build instructions](installer/README.md) for MSI packaging.

## Roadmap and license

The [roadmap](https://usbmonitor.kjdev.uk/#roadmap) covers proposed snapshot comparison, filtering, and broader hardware coverage. Issues and source contributions are welcome. USB Monitor is [MIT licensed](LICENSE). See [third-party notices](THIRD_PARTY_NOTICES) for its Windows runtime dependencies.
