[CmdletBinding()]
param([ValidateSet('StopOnly','Motor','Shake','Shake16x5','Full20Hz5s','Observe')][string]$Mode='StopOnly')
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
trap {
    ($_ | Out-String) + $_.ScriptStackTrace | Set-Content -LiteralPath (Join-Path $root 'artifacts\capture-fex-usb-error.txt') -Encoding utf8
    exit 1
}
$captureExe='C:\Program Files\USBPcap\USBPcapCMD.exe'
$principal=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if(-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Run this capture helper as administrator.' }
if(-not (Test-Path -LiteralPath $captureExe)) { throw 'USBPcap is not installed.' }
function Read-CaptureConfiguration([string[]]$Arguments) {
    # USBPcap is a GUI-subsystem executable: explicit files work in hidden PS 5.1.
    $name=Join-Path $root ('artifacts\usbpcap-config-'+[Guid]::NewGuid().ToString('N'))
    $process=Start-Process -FilePath $captureExe -WindowStyle Hidden -PassThru -Wait `
        -ArgumentList $Arguments -RedirectStandardOutput "$name.txt" -RedirectStandardError "$name-errors.txt"
    if($process.ExitCode -ne 0) { throw "USBPcap configuration query failed: $($process.ExitCode)" }
    Get-Content -LiteralPath "$name.txt"
}
$targets=@()
foreach($line in (Read-CaptureConfiguration @('--extcap-interfaces'))) {
    if($line -notmatch '^interface \{value=([^}]+)\}') { continue }
    $hub=$Matches[1]
    foreach($device in (Read-CaptureConfiguration @('--extcap-interface',$hub,'--extcap-config'))) {
        if($device -match '^value \{arg=99\}\{value=(\d+)\}\{display=\[\d+\] Logitech Formula Force EX USB\}') {
            $targets += [pscustomobject]@{Hub=$hub;Address=$Matches[1]}
        }
    }
}
if($targets.Count -ne 1) { throw "Expected one identified Formula Force EX, found $($targets.Count)." }
$target=$targets[0]
$stamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$relative="artifacts\fex-usb-$Mode-$stamp.pcap"
$pcap=Join-Path $root $relative
$prefix=Join-Path $root "artifacts\fex-usb-$Mode-$stamp"
Set-Location -LiteralPath $root
$capture=$null
try {
    # Never capture a complete hub or newly connected devices.
    $capture=Start-Process -FilePath $captureExe -WindowStyle Hidden -WorkingDirectory $root -PassThru `
        -ArgumentList @('-d',$target.Hub,'--devices',$target.Address,'--inject-descriptors','-o',$relative) `
        -RedirectStandardOutput "$prefix-capture.log" -RedirectStandardError "$prefix-capture-errors.log"
    $deadline=[DateTime]::UtcNow.AddSeconds(5)
    do {
        if($capture.HasExited) { throw 'USB capture exited before the test.' }
        if((Test-Path -LiteralPath $pcap) -and (Get-Item -LiteralPath $pcap).Length -ge 24) { break }
        Start-Sleep -Milliseconds 100
    } while([DateTime]::UtcNow -lt $deadline)
    if(-not (Test-Path -LiteralPath $pcap)) { throw 'Capture file did not appear; no test started.' }
    if($Mode -eq 'Observe') {
        $output='Observation only: 15 seconds, no commands sent by the capture helper.'
        Start-Sleep -Seconds 15
        $testExit=0
    } elseif($Mode -eq 'Full20Hz5s') {
        $output=& python (Join-Path $root 'tools\ffb_probe.py') --execute --shake --full-force --frequency 20 --level 127 --duration 5 2>&1 | Out-String
    } elseif($Mode -eq 'Shake16x5') {
        $output=& python (Join-Path $root 'tools\ffb_probe.py') --execute --shake --level 16 --duration 5 2>&1 | Out-String
    } elseif($Mode -eq 'Motor' -or $Mode -eq 'Shake') {
        # Explicit caller opt-in. Native tool revalidates VID/PID, CLSID and HardwareEnabled.
        $action=if($Mode -eq 'Shake'){'--shake-check'}else{'--motor-check'}
        $output=& (Join-Path $root 'artifacts\fex-alpha\x64\fex_gamecheck.exe') $action 2>&1 | Out-String
    } else {
        $output=& python (Join-Path $root 'tools\ffb_probe.py') --transport-check 2>&1 | Out-String
    }
    if($Mode -ne 'Observe') { $testExit=$LASTEXITCODE }
    $output | Set-Content -LiteralPath "$prefix-test.log" -Encoding utf8
    Start-Sleep -Milliseconds 500
} finally {
    # Only terminate this helper's own capture; the test process stops force independently.
    if($capture -and -not $capture.HasExited) {
        Stop-Process -InputObject $capture
        $capture.WaitForExit(3000) | Out-Null
    }
}
$result=[pscustomobject]@{Mode=$Mode;Hub=$target.Hub;Address=$target.Address;Capture=$pcap;TestExit=$testExit}
$result | ConvertTo-Json | Set-Content -LiteralPath "$prefix-result.json" -Encoding utf8
Write-Output $output
$result | ConvertTo-Json -Compress
if($testExit -ne 0) { exit $testExit }
