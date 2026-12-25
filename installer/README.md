# Build the USB Monitor MSI

Use Windows, PowerShell 7, WiX Toolset 5, and a Visual Studio C++ toolchain with the target architecture installed. Build the WinUI Release project for x64 or ARM64 and use the restore output for the same target. On an x64 host, the ARM64 compiler generates native ARM64 binaries. Execution still requires Windows on Arm.

```powershell
msbuild src/usb/UsbMonitor.WinUI.vcxproj /restore /p:Configuration=Release /p:Platform=x64
$runtime = 'C:\path\to\Visual Studio\VC\Redist\MSVC\<installed-version>'
$parameters = @{
    Architecture = 'x64'
    BuildDirectory = 'build-usb-monitor-winui/x64/Release'
    ProjectAssets = 'build-usb-monitor-winui/obj/project.assets.json'
    VCRedistDirectory = $runtime
    OutputDirectory = 'build-installers'
}
.\installer\Build-Msi.ps1 @parameters
```

For ARM64, use `/p:Platform=ARM64` and a matching installed toolset, change `Architecture` and `BuildDirectory` to ARM64, and supply the matching restore output. The installer includes the WinUI runtime, app-local Visual C++ runtime, project documentation, and dependency notices.

The MSI installs per machine, places the Start menu shortcut, appends its folder to the system PATH, and removes that PATH entry when uninstalled. Product and upgrade behavior apply across installation of x64 and ARM64 builds of this release.
