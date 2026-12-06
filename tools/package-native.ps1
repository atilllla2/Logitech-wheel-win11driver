param()
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$package = Join-Path $projectRoot 'artifacts\fex-alpha'
if(Test-Path -LiteralPath (Join-Path $package 'installation-backup.json')) {
    throw 'The existing package is registered. Uninstall it before replacing its binaries.'
}
foreach($pair in @(@('x64','x64'),@('x86','Win32'))) {
    $destination = Join-Path $package $pair[0]
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    foreach($file in @('fexff.dll','fex_tool.exe','fex_gamecheck.exe')) {
        Copy-Item -LiteralPath (Join-Path $projectRoot "build\native-$($pair[1])\Release\$file") -Destination $destination -Force
    }
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'register-driver.ps1') -Destination (Join-Path $package 'Register-Fex.ps1') -Force
Copy-Item -LiteralPath (Join-Path $projectRoot 'README.md') -Destination (Join-Path $package 'README.md') -Force
Get-ChildItem -LiteralPath $package -Recurse -File | Where-Object Extension -in @('.dll','.exe','.ps1') |
    Get-FileHash -Algorithm SHA256 | Select-Object Path,Hash |
    ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $package 'sha256.json') -Encoding utf8
Write-Output "Reviewable alpha package: $package"
