[CmdletBinding()]
param(
    [ValidateSet('Status','Enable','Disable')][string]$Action='Status',
    [ValidateRange(0,127)][int]$Limit=32,
    [string]$PackageRoot=$PSScriptRoot
)
$ErrorActionPreference='Stop'
$PackageRoot=[IO.Path]::GetFullPath($PackageRoot)
$clsid='{9E657332-7310-44C7-B2A7-B0E826FCE294}'
if($Action -ne 'Status') {
    foreach($pair in @(@('Registry64','x64'),@('Registry32','x86'))) {
        $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]$pair[0])
        $server=$base.OpenSubKey("Software\Classes\CLSID\$clsid\InProcServer32")
        try {
            $expected=Join-Path $PackageRoot "$($pair[1])\fexff.dll"
            if(-not $server -or $server.GetValue('') -ne $expected) { throw 'Install this EX package first; its DLL is not registered.' }
        } finally {if($server){$server.Dispose()};$base.Dispose()}
    }
}
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
$key=$base.OpenSubKey('Software\FormulaForceEX',($Action -ne 'Status'))
try {
    if(-not $key){throw 'EX configuration is not installed.'}
    if($Action -eq 'Enable') {
        $key.SetValue('OutputLimit',$Limit,[Microsoft.Win32.RegistryValueKind]::DWord)
        $key.SetValue('HardwareEnabled',[int]1,[Microsoft.Win32.RegistryValueKind]::DWord)
    } elseif($Action -eq 'Disable') {
        $key.SetValue('HardwareEnabled',[int]0,[Microsoft.Win32.RegistryValueKind]::DWord)
    }
    [pscustomobject]@{HardwareEnabled=$key.GetValue('HardwareEnabled');OutputLimit=$key.GetValue('OutputLimit')}
    if($Action -ne 'Status'){Write-Output 'Restart all games/controller tools for this setting to take effect.'}
} finally {if($key){$key.Dispose()};$base.Dispose()}
