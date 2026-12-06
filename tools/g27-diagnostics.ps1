[CmdletBinding()]
param([switch]$Exercise)
$ErrorActionPreference='Stop'
$report = Join-Path $PSScriptRoot ('G27-report-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.txt')
function Log([string]$Text) {
    $Text | Out-File -LiteralPath $report -Append -Encoding utf8
    Write-Output $Text
}
function Run-Check([string]$Label,[string]$File,[string[]]$Arguments) {
    Log "`r`n=== $Label ==="
    if(-not(Test-Path -LiteralPath $File)){Log "MISSING: $File";return}
    $ErrorActionPreference='Continue'
    try {
        $text = & $File @Arguments 2>&1 | Out-String
        $code = $LASTEXITCODE
        Log $text.TrimEnd()
        Log "Exit code: $code"
    } catch { Log "Check error: $_" }
}
Log 'Logitech G27 experimental driver - local test report'
Log ('Time: ' + [DateTimeOffset]::Now.ToString('o'))
Log ('Windows: ' + [Environment]::OSVersion.VersionString)
Log ('PowerShell: ' + $PSVersionTable.PSVersion.ToString())
Log 'No report is uploaded automatically. Hardware output is disabled by the installer.'
foreach($architecture in @('x64','x86')) {
    $folder = Join-Path $PSScriptRoot $architecture
    Run-Check "$architecture software self-test (no wheel needed)" (Join-Path $folder 'g27_selftest.exe') @((Join-Path $folder 'fexff.dll'))
}
Run-Check 'USB model, revision and HID reports' (Join-Path $PSScriptRoot 'x64\g27_tool.exe') @('--list')
Run-Check 'Windows Gaming Input recognition' (Join-Path $PSScriptRoot 'x64\g27_wgi_probe.exe') @()
foreach($architecture in @('x64','x86')) {
    Run-Check "$architecture DirectInput recognition" (Join-Path $PSScriptRoot "$architecture\g27_gamecheck.exe") @('--inspect')
    if($Exercise) {
        Run-Check "$architecture all 12 effect callbacks - output disabled" (Join-Path $PSScriptRoot "$architecture\g27_gamecheck.exe") @('--exercise')
    }
}
Log "`r`n=== Per-user installation ==="
try { Log ((& (Join-Path $PSScriptRoot 'Register-G27.ps1') -Action Status | Format-List | Out-String).TrimEnd()) }
catch { Log "Registry check: $_" }
Log "`r`n=== Legacy Logitech filter status ==="
Run-Check 'WmHidLo' (Join-Path $env:SystemRoot 'System32\sc.exe') @('query','WmHidLo')
Run-Check 'WmFilter' (Join-Path $env:SystemRoot 'System32\sc.exe') @('query','WmFilter')
Log "`r`n=== Memory integrity state (read-only) ==="
try {
    $guard = Get-CimInstance -Namespace root\Microsoft\Windows\DeviceGuard -ClassName Win32_DeviceGuard
    Log (($guard | Select-Object VirtualizationBasedSecurityStatus,SecurityServicesConfigured,SecurityServicesRunning |
        Format-List | Out-String).TrimEnd())
} catch { Log "Unavailable: $_" }
Log "`r`nReport complete. A software PASS does not prove physical G27 compatibility."
Write-Output "Report saved: $report"
