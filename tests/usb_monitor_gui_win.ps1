param(
    [Parameter(Mandatory)]
    [string]$Executable
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$exe = (Resolve-Path -LiteralPath $Executable).Path
$process = Start-Process -FilePath $exe -ArgumentList '/GUI' -WorkingDirectory (Split-Path -Parent $exe) -PassThru
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    while ($process.MainWindowHandle -eq [IntPtr]::Zero -and !$process.HasExited -and [DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 100
        $process.Refresh()
    }
    $handle = $process.MainWindowHandle
    if ($handle -eq [IntPtr]::Zero) { throw 'USB Monitor did not open a GUI window.' }

    $root = [System.Windows.Automation.AutomationElement]::FromHandle($handle)
    $scope = [System.Windows.Automation.TreeScope]::Descendants
    $all = [System.Windows.Automation.Condition]::TrueCondition
    $names = @($root.FindAll($scope,$all) | ForEach-Object { $_.Current.Name })
    foreach ($caption in @('Link','Bus max (mA)','Power capability','USB-C PD contract')) {
        if ($caption -notin $names) { throw "Missing table column: $caption" }
    }
    if ('Port details' -in $names) { throw 'The Port details button is still present.' }

    $devices = @(& $exe /CLI list | ConvertFrom-Csv -Delimiter "`t")
    if ($LASTEXITCODE -ne 0) { throw 'CLI inventory failed.' }
    $rowType = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::ListItem)
    $checked = 0
    foreach ($row in $root.FindAll($scope,$rowType)) {
        $cells = @($row.FindAll($scope,$all) | ForEach-Object { $_.Current.Name })
        $device = $devices | Where-Object { $_.Device -in $cells -and $_.Location -in $cells } | Select-Object -First 1
        if (!$device) { continue }
        $detail = & $exe /CLI details $device.Instance | Where-Object { $_ -like 'USB power:*' }
        if ($LASTEXITCODE -ne 0) { throw 'CLI device details failed.' }
        if ($detail -match '^USB power: (\d+) mA advertised max \u00B7 (Self power supported|Bus powered)$') {
            $capability = if ($Matches[2] -eq 'Self power supported') { 'Self power capable' } else { 'Bus powered' }
            if ($Matches[1] -notin $cells -or $capability -notin $cells) {
                throw "GUI power cells differ from device details for $($device.Device)."
            }
        } elseif ($detail -ne 'USB power: configuration data unavailable' -or [string][char]0x2014 -notin $cells) {
            throw "GUI power cells did not represent missing configuration for $($device.Device)."
        }
        $checked++
    }
    if ($devices -and !$checked) { throw 'No inventory row verified against the GUI.' }
    Write-Output "Verified GUI table headers and power values in $checked device rows."

    $nameProperty = [System.Windows.Automation.AutomationElement]::NameProperty
    $graphType = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::CheckBox)
    $graph = $root.FindFirst($scope,$graphType)
    $graphCondition = $null
    if ($graph) {
        $graphCondition = [System.Windows.Automation.AndCondition]::new($graphType,
            [System.Windows.Automation.PropertyCondition]::new($nameProperty,$graph.Current.Name))
        $graph.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle()
    }
    $buttonType = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::Button)
    $deviceHeader = $root.FindFirst($scope,[System.Windows.Automation.AndCondition]::new(
        $buttonType,[System.Windows.Automation.PropertyCondition]::new($nameProperty,'Device')))
    if (!$deviceHeader) { throw 'Device header is not a button.' }
    foreach ($descending in @($false,$true)) {
        $deviceHeader.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
        $arrow = if ($descending) { [char]0x2193 } else { [char]0x2191 }
        $condition = [System.Windows.Automation.AndCondition]::new(
            $buttonType,[System.Windows.Automation.PropertyCondition]::new($nameProperty,"Device $arrow"))
        $deadline = [DateTime]::UtcNow.AddSeconds(5)
        do {
            Start-Sleep -Milliseconds 100
            $deviceHeader = $root.FindFirst($scope,$condition)
        } while (!$deviceHeader -and [DateTime]::UtcNow -lt $deadline)
        if (!$deviceHeader) { throw "Device header did not show $arrow." }
        if ($devices.Count) {
            $sortArgs = @('list','--sort','device')
            if ($descending) { $sortArgs += '--desc' }
            $expected = @(& $exe @sortArgs | ConvertFrom-Csv -Delimiter "`t")
            if ($LASTEXITCODE -ne 0) { throw 'Sorted CLI inventory failed.' }
            $firstRow = $root.FindFirst($scope,$rowType)
            $firstCells = @($firstRow.FindAll($scope,$all) | ForEach-Object { $_.Current.Name })
            if ($expected[0].Device -notin $firstCells -or $expected[0].Location -notin $firstCells) {
                throw "GUI order does not match the $arrow sort."
            }
        }
    }
    if ($graphCondition) {
        $graph = $root.FindFirst($scope,$graphCondition)
        if (!$graph -or $graph.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Current.ToggleState -ne
            [System.Windows.Automation.ToggleState]::On) {
            throw 'Sorting changed which device was graphed.'
        }
    }
    Write-Output 'Verified clickable WinUI headers and both sort directions.'
} finally {
    if (!$process.HasExited) {
        $null = $process.CloseMainWindow()
        $null = $process.WaitForExit(5000)
    }
}
