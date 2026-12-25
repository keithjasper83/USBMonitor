# USB Monitor user guide

[Download v1.0.0](https://github.com/keithjasper83/USBMonitor/releases/tag/v1.0.0) · [Product website](https://usbmonitor.kjdev.uk/) · [Source README](../README.md)

## Install and launch

Choose the architecture under **Settings → System → About → System type**. Use the x64 MSI for Intel or AMD and the ARM64 MSI for Windows on Arm. The ARM64 build is a native cross-build and has yet to be run on Arm hardware.

Run the MSI and approve the administrator prompt. The default folder is `%ProgramFiles%\USB Monitor`. The installer adds a Start menu shortcut and appends the folder to the system PATH. Open a new PowerShell or Command Prompt and run `Get-Command usb-monitor` in PowerShell or `where usb-monitor` in Command Prompt. Uninstall through **Settings → Apps → Installed apps**.

For the portable x64 ZIP, extract the full folder anywhere writable and keep the runtime files beside the executable. In PowerShell, run `.\usb-monitor.exe` from that folder, or add the **folder** to PATH in Windows Environment Variables and start a new terminal. The release targets Windows 11 24H2 and later.

| Launch | Behavior |
| --- | --- |
| Double-click the executable | Open the Windows desktop app |
| `usb-monitor.exe /GUI` | Open the Windows desktop app explicitly |
| `usb-monitor.exe /TUI` | Open the interactive console table |
| `usb-monitor.exe /CLI list` | Print the current device inventory |

## Device table and traffic

Click any desktop heading to sort by that column. A second click flips the arrow. The TUI uses **Left/Right** to pick the sort column and **S** to flip its direction. Selection and graph state follow the device when the order changes.

| Field | Meaning |
| --- | --- |
| Device max | USB speed capability reported or derived from device descriptors and Windows enumeration |
| Port | Speed class reported for the port or its companion path |
| Link | Negotiated USB data speed |
| Est. port type | Windows-derived connector estimate, including internal, USB-C, likely USB-A, or unavailable |
| Link use | USB payload percentage relative to the negotiated link. USB 2 combines RX and TX, while SuperSpeed uses the busier direction. |
| Receive / Send | Per-device payload rate from completed USB requests. Data can be unavailable when Windows cannot map the device to the trace. |
| Bus max (mA) | Advertised maximum bus current for the active USB configuration |
| Power capability | Bus-powered configuration or self-power support as advertised by the device |
| USB-C PD contract | Unavailable when a Windows hub query cannot expose the negotiated contract |

Tick **Graph** in the desktop table, or press **Space** on the selected TUI row. Graphs show up to 60 seconds. **Enable traffic** requests elevation in the desktop app when Windows denies tracing. Start the terminal as administrator for traffic sampling when required. A value marked **≤** in Link use uses the minimum of the reported speed class as its denominator. Payload excludes USB protocol overhead and traffic from other devices.

For physical voltage, current, and watts, use an appropriate electrical measurement source. Bus max is configuration metadata.

## CLI reference

```powershell
.\usb-monitor.exe /CLI --help
.\usb-monitor.exe list --sort link --desc
.\usb-monitor.exe details 'INSTANCE_ID_FROM_LIST'
.\usb-monitor.exe watch --samples 10 --sort receive --desc
```

- **list** supports `device`, `instance`, `location`, `connector`, `device-max`, `port`, and `link`.
- **details** takes the exact instance ID from the inventory. It includes the socket path, advertised power when available, and Windows socket history when available.
- **watch** accepts 1–3600 samples and defaults to 10. Sort keys are `device`, `instance`, `use`, `receive`, and `send`. Sorting applies within each sample. Use `--desc` for descending order.
- Redirected inventory and samples are UTF-8 TSV. Empty transfer fields mean unavailable. An unrecognised instance returns exit code 1, and invalid syntax returns 2.

To save the executable’s UTF-8 bytes unchanged from Windows PowerShell or PowerShell 7, let `cmd.exe` handle redirection.

```powershell
cmd /d /c ".\usb-monitor.exe watch --samples 10 --sort receive --desc > usb-samples.tsv"
```

## Example troubleshooting workflows

**Slow external SSD:** Find the device, compare Device max, Port, and Link, then graph a repeatable file copy. Change one item at a time, such as the cable, port, or dock, and run the same workload again.

**Unexpected port path:** Move a known-good USB 3 device to the socket you’re investigating. Compare its reported location and speed, then use TUI or CLI details for companion-port information where Windows provides it.

**Capture device or dock:** Collect a few samples with the device idle and again under load. Compare negotiated link and RX/TX separately. Missing counters can indicate a trace-mapping limitation even when Windows enumerates the device.

## Verification and support

Use [GitHub issues](https://github.com/keithjasper83/USBMonitor/issues) for reproducible problems. Include the Windows version, application version, device and port type, relevant readings, and the steps to reproduce. Remove serials and private identifiers before posting. For contributing and tests, see [CONTRIBUTING.md](../CONTRIBUTING.md).
