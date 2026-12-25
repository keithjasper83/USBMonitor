param(
    [Parameter(Mandatory)]
    [ValidateSet('x64','arm64')]
    [string]$Architecture,
    [Parameter(Mandatory)]
    [string]$BuildDirectory,
    [Parameter(Mandatory)]
    [string]$ProjectAssets,
    [Parameter(Mandatory)]
    [string]$VCRedistDirectory,
    [Parameter(Mandatory)]
    [string]$OutputDirectory,
    [string]$WixPath = 'wix'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$exe = Get-Item -LiteralPath (Join-Path $build 'usb-monitor.exe')
$version = $exe.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'The executable has no release version.' }

$reader = [IO.BinaryReader]::new($exe.OpenRead())
try {
    if ($reader.ReadUInt16() -ne 0x5A4D) { throw 'The executable is missing its MZ header.' }
    $reader.BaseStream.Position = 0x3C
    $reader.BaseStream.Position = $reader.ReadUInt32()
    if ($reader.ReadUInt32() -ne 0x4550) { throw 'The executable is missing its PE header.' }
    $expectedMachine = if ($Architecture -eq 'arm64') { 0xAA64 } else { 0x8664 }
    if ($reader.ReadUInt16() -ne $expectedMachine) { throw "The executable is not native $Architecture." }
} finally {
    $reader.Dispose()
}

$output = [IO.Directory]::CreateDirectory($OutputDirectory).FullName
$msi = Join-Path $output "USBMonitor-$version-windows-$Architecture.msi"
if (Test-Path -LiteralPath $msi) { throw "Output already exists: $msi" }
$temp = [IO.Directory]::CreateTempSubdirectory('usb-monitor-msi-').FullName
$payload = Join-Path $temp 'payload'
[IO.Directory]::CreateDirectory($payload) | Out-Null
try {
    $files = Get-ChildItem -LiteralPath $build -File -Recurse
    foreach ($file in $files) {
        if ($file.Extension -in @('.pdb','.ilk','.lib','.exp')) { continue }
        $target = Join-Path $payload ([IO.Path]::GetRelativePath($build,$file.FullName))
        [IO.Directory]::CreateDirectory((Split-Path -Parent $target)) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $target
    }
    $redist = Get-ChildItem -LiteralPath (Join-Path $VCRedistDirectory $Architecture) -Directory -Filter 'Microsoft.VC*.CRT'
    if (@($redist).Count -ne 1) { throw "Expected one VC runtime directory for $Architecture." }
    Get-ChildItem -LiteralPath $redist.FullName -File -Filter '*.dll' | Copy-Item -Destination $payload
    foreach ($file in @('LICENSE','README.md','CONTRIBUTING.md','THIRD_PARTY_NOTICES','docs/USER_GUIDE.md')) {
        $target = Join-Path $payload $file
        [IO.Directory]::CreateDirectory((Split-Path -Parent $target)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $root $file) -Destination $target
    }

    $assets = Get-Content -LiteralPath $ProjectAssets -Raw | ConvertFrom-Json -AsHashtable
    foreach ($package in $assets.libraries.Keys) {
        if ($package -match 'SDK\.BuildTools') { continue }
        $location = $assets.packageFolders.Keys | ForEach-Object { Join-Path $_ $assets.libraries[$package].path } |
            Where-Object { Test-Path -LiteralPath $_ -PathType Container } | Select-Object -First 1
        if (!$location) { throw "Missing restored package: $package" }
        $notices = @(Get-ChildItem -LiteralPath $location -File | Where-Object Name -Match 'license|notice')
        if (!$notices) { continue }
        $folder = Join-Path $payload ('licenses/' + ($package -replace '/','-'))
        [IO.Directory]::CreateDirectory($folder) | Out-Null
        $notices | Copy-Item -Destination $folder
    }

    $wixArgs = @('build',(Join-Path $PSScriptRoot 'USBMonitor.wxs'),'-arch',$Architecture,
                 '-d',"ProductVersion=$version",'-b',"payload=$payload",'-pdbtype','none','-o',$msi)
    & $WixPath @wixArgs
    if ($LASTEXITCODE -ne 0) { throw "WiX failed with exit $LASTEXITCODE." }
    Get-Item -LiteralPath $msi
} finally {
    $tempRoot = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath()) + [IO.Path]::DirectorySeparatorChar
    if (!$temp.StartsWith($tempRoot,[StringComparison]::OrdinalIgnoreCase) -or
        ((Get-Item -LiteralPath $temp).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected staging directory: $temp"
    }
    [IO.Directory]::Delete($temp,$true)
}
