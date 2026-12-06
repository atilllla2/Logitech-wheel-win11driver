param()
$ErrorActionPreference='Stop'
$root = Split-Path -Parent $PSScriptRoot
$package = Join-Path $root 'artifacts\g27-alpha'
if(Test-Path -LiteralPath (Join-Path $package 'installation-backup.json')){throw 'The G27 package is registered; restore it before replacing files.'}
New-Item -ItemType Directory -Path $package -Force | Out-Null
$files = [Collections.Generic.List[string]]::new()
foreach($pair in @(@('x64','x64'),@('x86','Win32'))) {
    $destination=Join-Path $package $pair[0]
    $source=Join-Path $root "build\native-$($pair[1])\Release"
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    foreach($file in @('fexff.dll','g27_tool.exe','g27_gamecheck.exe','g27_wgi_probe.exe')) {
        Copy-Item -LiteralPath (Join-Path $source $file) -Destination $destination -Force
        $files.Add((Join-Path $destination $file))
    }
    Copy-Item -LiteralPath (Join-Path $source 'fex_com_tests.exe') -Destination (Join-Path $destination 'g27_selftest.exe') -Force
    $files.Add((Join-Path $destination 'g27_selftest.exe'))
}
foreach($pair in @(@('register-driver.ps1','Register-Driver.ps1'),@('g27-register.ps1','Register-G27.ps1'),@('g27-diagnostics.ps1','Collect-G27Diagnostics.ps1'))) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $pair[0]) -Destination (Join-Path $package $pair[1]) -Force
    $files.Add((Join-Path $package $pair[1]))
}
Copy-Item -LiteralPath (Join-Path $root 'docs\G27-KEZDD-ITT.txt') -Destination (Join-Path $package 'KEZDD-ITT.txt') -Force
$files.Add((Join-Path $package 'KEZDD-ITT.txt'))
$commands = @{
    '01-Tesztjelentes.cmd'='powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-G27Diagnostics.ps1"'
    '02-Telepites.cmd'='powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Register-G27.ps1" -Action Install'
    '03-Bemeneti-teszt.cmd'='"%~dp0x64\g27_gamecheck.exe" --inputs'
    '04-Effektus-API-teszt.cmd'='powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-G27Diagnostics.ps1" -Exercise'
    '05-Visszaallitas.cmd'='powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Register-G27.ps1" -Action Uninstall'
}
foreach($name in $commands.Keys) {
    @('@echo off',$commands[$name],'echo.','pause') | Set-Content -LiteralPath (Join-Path $package $name) -Encoding ascii
    $files.Add((Join-Path $package $name))
}
@('@echo off','echo Rogzitett kormany, szabad elfordulas, bezart jatekok es elerheto tapellatas szukseges.',
  'choice /C YN /M "Indulhat a 0.2 masodperces gyenge motorproba?"',
  'if errorlevel 2 exit /b 0','"%~dp0x64\g27_tool.exe" --pulse --execute','echo.','pause') |
  Set-Content -LiteralPath (Join-Path $package '06-Rovid-motorproba.cmd') -Encoding ascii
$files.Add((Join-Path $package '06-Rovid-motorproba.cmd'))
[pscustomobject]@{version='0.2.0-alpha'; model='Logitech G27'; usb='046d:c29b'; hardware_tested=$false;
    hardware_enabled_by_default=$false; formula_installation_modified=$false} |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $package 'validation-status.json') -Encoding utf8
$files.Add((Join-Path $package 'validation-status.json'))
$manifest = foreach($file in $files) {
    $hash=Get-FileHash -LiteralPath $file -Algorithm SHA256
    [pscustomobject]@{file=$file.Substring($package.Length+1); sha256=$hash.Hash.ToLowerInvariant()}
}
$manifest | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $package 'sha256.json') -Encoding utf8
$files.Add((Join-Path $package 'sha256.json'))
$zip=Join-Path $root 'artifacts\LogitechG27-0.2.0-alpha.zip'
# Archive an explicit allowlist, never a tester's backup or diagnostic report.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$stream=[IO.File]::Open($zip,[IO.FileMode]::Create,[IO.FileAccess]::Write)
try {
    $archive=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create,$false)
    try {
        foreach($file in $files) {
            $relative=$file.Substring($package.Length+1).Replace('\','/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$file,$relative,[IO.Compression.CompressionLevel]::Optimal)|Out-Null
        }
    } finally {$archive.Dispose()}
} finally {$stream.Dispose()}
Write-Output "G27 test package created (not installed): $zip"
