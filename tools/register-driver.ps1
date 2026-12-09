[CmdletBinding()]
param(
    [ValidateSet('Install','Uninstall','Status','Plan')][string]$Action = 'Status',
    [string]$PackageRoot = $PSScriptRoot,
    [ValidateSet('FormulaForceEX','G27')][string]$Model = 'FormulaForceEX'
)
$ErrorActionPreference = 'Stop'
$PackageRoot = [IO.Path]::GetFullPath($PackageRoot)
$stateFile = Join-Path $PackageRoot 'installation-backup.json'
$g27 = $Model -eq 'G27'
$clsid = if($g27){'{9E657332-7310-44C7-B2A7-B0E826FCC29B}'}else{'{9E657332-7310-44C7-B2A7-B0E826FCE294}'}
$pidCode = if($g27){'C29B'}else{'C294'}
$oem = "System\CurrentControlSet\Control\MediaProperties\PrivateProperties\Joystick\OEM\VID_046D&PID_$pidCode"
$com = "Software\Classes\CLSID\$clsid"
$config = if($g27){'Software\LogitechG27'}else{'Software\FormulaForceEX'}
$roots = @($oem, $com, $config)
$views = @([Microsoft.Win32.RegistryView]::Registry64, [Microsoft.Win32.RegistryView]::Registry32)
if($Action -eq 'Plan') {
    [pscustomobject]@{model=$Model; clsid=$clsid; registry_roots=$roots; hardware_enabled=0} | ConvertTo-Json -Depth 4
    return
}

function Read-Tree([Microsoft.Win32.RegistryKey]$Parent, [string]$Path) {
    $key = $Parent.OpenSubKey($Path, $false)
    if (-not $key) { return [pscustomobject]@{ exists=$false; values=@(); children=@() } }
    try {
        $values = @($key.GetValueNames() | ForEach-Object {
            $name = $_
            $value = $key.GetValue($name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            $binary = $value -is [byte[]]
            [pscustomobject]@{ name=$name; kind=[string]$key.GetValueKind($name); binary=$binary
                data=$(if($binary){[Convert]::ToBase64String($value)}else{$value}) }
        })
        $children = @($key.GetSubKeyNames() | ForEach-Object {
            [pscustomobject]@{name=$_; tree=(Read-Tree $key $_)}
        })
        return [pscustomobject]@{exists=$true; values=$values; children=$children}
    } finally { $key.Dispose() }
}
function Write-Tree([Microsoft.Win32.RegistryKey]$Parent, [string]$Path, $Tree) {
    if (-not $Tree.exists) { return }
    $key = $Parent.CreateSubKey($Path, $true)
    try {
        foreach($value in $Tree.values) {
            $kind = [Microsoft.Win32.RegistryValueKind]$value.kind
            $data = $value.data
            if($value.binary) { $data = [Convert]::FromBase64String([string]$data) }
            elseif($kind -eq [Microsoft.Win32.RegistryValueKind]::DWord) { $data = [int]$data }
            elseif($kind -eq [Microsoft.Win32.RegistryValueKind]::QWord) { $data = [long]$data }
            elseif($kind -eq [Microsoft.Win32.RegistryValueKind]::MultiString) { $data = [string[]]$data }
            else { $data = [string]$data }
            $key.SetValue([string]$value.name, $data, $kind)
        }
        foreach($child in $Tree.children) {
            if([string]::IsNullOrEmpty($child.name) -or $child.name.Contains('\')) { throw 'Invalid backup child key' }
            Write-Tree $key $child.name $child.tree
        }
    } finally { $key.Dispose() }
}
function Restore-Backup($Backup) {
    if($Backup.schema -ne 1 -or $Backup.clsid -ne $clsid) { throw 'Unexpected backup format' }
    if($Backup.model -and $Backup.model -ne $Model) { throw 'Backup belongs to a different wheel model' }
    foreach($entry in $Backup.entries) {
        if($entry.path -notin $roots -or $entry.view -notin @('Registry64','Registry32')) { throw 'Unexpected registry backup target' }
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,
            [Microsoft.Win32.RegistryView]$entry.view)
        try {
            $base.DeleteSubKeyTree([string]$entry.path, $false)
            Write-Tree $base $entry.path $entry.tree
        } finally { $base.Dispose() }
    }
}
function Set-Value($Base,[string]$Path,[string]$Name,$Value,[Microsoft.Win32.RegistryValueKind]$Kind) {
    # PowerShell can enumerate byte arrays returned by conditional expressions.
    if($Kind -eq [Microsoft.Win32.RegistryValueKind]::Binary) { $Value = [byte[]]$Value }
    elseif($Kind -eq [Microsoft.Win32.RegistryValueKind]::DWord) { $Value = [int]$Value }
    elseif($Kind -eq [Microsoft.Win32.RegistryValueKind]::String) { $Value = [string]$Value }
    $key = $Base.CreateSubKey($Path, $true)
    try { $key.SetValue($Name,$Value,$Kind) } finally { $key.Dispose() }
}
function Bytes([uint32[]]$Values) {
    $result = [Collections.Generic.List[byte]]::new()
    foreach($value in $Values) { $result.AddRange([BitConverter]::GetBytes($value)) }
    return ,$result.ToArray()
}
if($Action -eq 'Status') {
    foreach($view in $views) {
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,$view)
        try {
            $ff = $base.OpenSubKey("$oem\OEMForceFeedback")
            $server = $base.OpenSubKey("$com\InProcServer32")
            try {
                [pscustomobject]@{model=$Model; view=[string]$view; clsid=$(if($ff){$ff.GetValue('CLSID')});
                    dll=$(if($server){$server.GetValue('')}); backup=(Test-Path -LiteralPath $stateFile)}
            } finally { if($ff){$ff.Dispose()}; if($server){$server.Dispose()} }
        } finally { $base.Dispose() }
    }
    return
}
if($Action -eq 'Uninstall') {
    if(-not (Test-Path -LiteralPath $stateFile)) { throw 'Installation backup was not found' }
    $backup = Get-Content -LiteralPath $stateFile -Raw | ConvertFrom-Json
    Restore-Backup $backup
    # Keep an audit copy; do not recursively remove any package or system directory.
    Copy-Item -LiteralPath $stateFile -Destination (Join-Path $PackageRoot 'last-restored-backup.json') -Force
    Remove-Item -LiteralPath $stateFile
    Write-Output 'Previous per-user COM/OEM/config registry trees restored. Package binaries retained.'
    return
}
if(-not [Environment]::Is64BitOperatingSystem) { throw 'This package expects 64-bit Windows' }
if(Test-Path -LiteralPath $stateFile) { throw 'Already installed or interrupted install; restore the backup before installing again' }
$dlls = @{
    Registry64=(Join-Path $PackageRoot 'x64\fexff.dll')
    Registry32=(Join-Path $PackageRoot 'x86\fexff.dll')
}
foreach($dll in $dlls.Values) {
    if(-not (Test-Path -LiteralPath $dll)) { throw "Missing driver binary: $dll" }
}
$entries = @()
# Snapshot both registry views before changing either view (some keys are shared).
foreach($view in $views) {
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,$view)
    try {
        foreach($path in $roots) {
            $entries += [pscustomobject]@{view=[string]$view; path=$path; tree=(Read-Tree $base $path)}
        }
    } finally { $base.Dispose() }
}
$backup = [pscustomobject]@{schema=1; model=$Model; clsid=$clsid; created=[DateTimeOffset]::Now.ToString('o'); entries=$entries}
$backup | ConvertTo-Json -Depth 80 | Set-Content -LiteralPath $stateFile -Encoding utf8
try {
    foreach($view in $views) {
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,$view)
        try {
            Set-Value $base "$com\InProcServer32" '' $dlls[[string]$view] String
            Set-Value $base "$com\InProcServer32" 'ThreadingModel' 'Both' String
            Set-Value $base $config 'HardwareEnabled' 0 DWord
            Set-Value $base $config 'OutputLimit' 8 DWord
            Set-Value $base $config 'TraceEnabled' 0 DWord
            $displayName = if($g27){'Logitech G27 Racing Wheel USB'}else{'Logitech Formula Force EX USB'}
            Set-Value $base $oem 'OEMName' $displayName String
            # G27 values verified against Logitech's wmjoyhid.inf SNW section (23 buttons).
            $oemData = if($g27){[byte[]](0x43,0,0x88,0x10,0x17,0,0,0)}else{[byte[]](0x43,0,8,0x10,12,0,0,0)}
            Set-Value $base $oem 'OEMData' $oemData Binary
            Set-Value $base "$oem\Axes\0" '' 'Wheel axis' String
            Set-Value $base "$oem\Axes\0" 'Attributes' (Bytes @(0x8101)) Binary
            Set-Value $base "$oem\Axes\0" 'FFAttributes' (Bytes @(10,256)) Binary
            if($g27) {
                # This alpha drives only the steering actuator, not a second axis.
                Set-Value $base "$oem\Axes\1" '' 'Combined pedals' String
                Set-Value $base "$oem\Axes\1" 'Attributes' (Bytes @(0x8100)) Binary
                $secondAxis = $base.OpenSubKey("$oem\Axes\1",$true)
                try{$secondAxis.DeleteValue('FFAttributes',$false)}finally{$secondAxis.Dispose()}
                Set-Value $base "$oem\Axes\2" '' 'Accelerator' String
                Set-Value $base "$oem\Axes\5" '' 'Brake' String
                Set-Value $base "$oem\Axes\6" '' 'Clutch' String
            }
            # Explicitly override all 12 standard GUIDs, including inherited LGS entries.
            $base.DeleteSubKeyTree("$oem\OEMForceFeedback", $false)
            Set-Value $base "$oem\OEMForceFeedback" 'CLSID' $clsid String
            Set-Value $base "$oem\OEMForceFeedback" 'Attributes' (Bytes @(0,4000,4000)) Binary
            $names = @('Constant force','Ramp force','Square wave','Sine wave','Triangle wave','Sawtooth up','Sawtooth down',
                'Spring','Damper','Inertia','Friction','Custom force')
            for($i=0; $i -lt $names.Count; $i++) {
                $guid = '{{{0:X8}-8E33-11D0-9AD0-00A0C9A06E35}}' -f (0x13541c20+$i)
                $path = "$oem\OEMForceFeedback\Effects\$guid"
                $type = if($i -eq 0){1}elseif($i -eq 1){2}elseif($i -lt 7){3}elseif($i -lt 11){4}else{5}
                # Supported parameters: duration, sample period, gain, axes,
                # Cartesian direction, envelope, type-specific parameters, start delay.
                Set-Value $base $path '' $names[$i] String
                $effectType = if($type -eq 4){0xd804}else{0x8600+$type}
                $parameters = if($type -eq 4){0x327}else{0x3e7}
                Set-Value $base $path 'Attributes' (Bytes @([uint32]($i+1),[uint32]$effectType,[uint32]$parameters,[uint32]$parameters,0x70)) Binary
            }
        } finally { $base.Dispose() }
    }
} catch {
    $failure = $_
    Restore-Backup $backup
    Remove-Item -LiteralPath $stateFile
    throw $failure
}
Write-Output "Registered $Model x64/x86 DirectInput driver for the current user. Hardware output is DISABLED."
Write-Output "Backup: $stateFile"
